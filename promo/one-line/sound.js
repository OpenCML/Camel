// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A sketch of the score, made in the browser: dry clicks for the line-by-line half, silence, then width.
// score(ac, from) schedules everything after second `from` and returns the node to stop.
function score(ac, from) {
    const bus = ac.createGain(), t0 = ac.currentTime + 0.05 - from;
    bus.gain.value = 0.5;
    bus.connect(ac.destination);
    const noise = ac.createBuffer(1, ac.sampleRate, ac.sampleRate);
    noise.getChannelData(0).forEach((_, i, d) => (d[i] = Math.random() * 2 - 1));

    function tone(at, len, f0, f1, vol, type = 'sine', pan = 0, attack = 0.004) {
        if (at < from) return;
        const o = ac.createOscillator(), g = ac.createGain(), p = ac.createStereoPanner();
        o.type = type;
        o.frequency.setValueAtTime(f0, t0 + at);
        o.frequency.exponentialRampToValueAtTime(f1, t0 + at + len);
        g.gain.setValueAtTime(0.0001, t0 + at);
        g.gain.exponentialRampToValueAtTime(vol, t0 + at + attack);
        if (len > 5) g.gain.exponentialRampToValueAtTime(vol * 0.45, t0 + at + len - 1.2); // a chord holds, then goes
        g.gain.exponentialRampToValueAtTime(0.0001, t0 + at + len);
        p.pan.value = pan;
        o.connect(g).connect(p).connect(bus);
        o.start(t0 + at);
        o.stop(t0 + at + len);
    }
    function hiss(at, len, freq, vol) {
        if (at < from) return;
        const s = ac.createBufferSource(), f = ac.createBiquadFilter(), g = ac.createGain();
        s.buffer = noise;
        s.loop = true;
        f.type = 'bandpass';
        f.frequency.value = freq;
        g.gain.setValueAtTime(vol, t0 + at);
        g.gain.exponentialRampToValueAtTime(0.0001, t0 + at + len);
        s.connect(f).connect(g).connect(bus);
        s.start(t0 + at);
        s.stop(t0 + at + len);
    }

    for (const [at] of LINES) { hiss(at, 0.05, 2600, 1.2); tone(at, 0.09, 190, 90, 0.5); }
    for (let b = 0; b < 16.4; b += 0.45) if (b < 13.3) tone(b, 0.07, 70, 48, 0.55);
    for (const g of [STEP, ROUTE]) for (const at of Object.values(g.born)) tone(at, 0.16, 1318, 1318, 0.09);
    tone(13.3, 0.5, 62, 58, 0.5, 'square');
    tone(13.45, 0.4, 66, 61, 0.3, 'sawtooth');
    hiss(16.5, 0.45, 900, 2.2);
    tone(16.5, 0.9, 110, 34, 0.9);
    tone(18.8, 0.12, 440, 440, 0.2, 'sine', -0.9);
    for (let k = 0; k < 3; k++) tone(20.5 + k * 0.6, 0.12, 311, 311, 0.2, 'sine', 0.9);
    tone(24.4, 2.1, 220, 880, 0.1, 'sine', 0, 1.8);
    hiss(26.5, 0.7, 500, 2.4);
    tone(26.5, 2.2, 90, 28, 1);
    for (const [f, pan] of [[130.8, -0.8], [196, 0.8], [261.6, -0.4], [329.6, 0.4], [493.9, 0]]) tone(26.5, 7, f, f, 0.13, 'triangle', pan);
    for (const [at] of FORMS) { tone(at, 0.35, 120, 42, 0.8); hiss(at, 0.06, 4200, 1); }
    for (const [f, pan] of [[110, 0], [164.8, -0.8], [220, 0.8], [329.6, -0.3], [440, 0.3]]) tone(34.5, 9.2, f, f, 0.13, 'triangle', pan, 0.3);
    Object.keys(TOKENS).forEach((_, i) => tone(37.55 + TOKENS[Object.keys(TOKENS)[i]][3] * 0.3 + (i % 3) * 0.04, 0.5, [440, 494, 554, 659, 740][i % 5] * (i < 5 ? 1 : 2), [440, 494, 554, 659, 740][i % 5] * (i < 5 ? 1 : 2), 0.07, 'sine', (i % 3) - 1));
    return bus;
}
