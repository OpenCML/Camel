// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Plays the film. `?t=12.5` shows one frame; `?sheet=1.0,2.5,...` shows several side by side.
const canvas = document.getElementById('c'), ctx = canvas.getContext('2d'), button = document.getElementById('start');
const query = new URLSearchParams(location.search);
let now = 0, began = 0, playing = false, audio = null, bus = null;

function pause() {
    playing = false;
    if (bus) bus.disconnect();
    bus = null;
}
function play(from) {
    pause();
    audio ||= new AudioContext();
    audio.resume();
    now = from >= LENGTH ? 0 : Math.max(0, from);
    began = performance.now() - now * 1000;
    bus = score(audio, now);
    playing = true;
}
function tick() {
    if (playing) {
        now = (performance.now() - began) / 1000;
        if (now >= LENGTH) { now = LENGTH - 0.01; pause(); }
        draw(ctx, now);
    }
    requestAnimationFrame(tick);
}

if (query.has('t') || query.has('sheet')) {
    button.remove();
    const times = (query.get('sheet') || query.get('t')).split(',').map(Number);
    const paint = () => {
        const n = Math.ceil(Math.sqrt(times.length));
        ctx.reset();
        times.forEach((t, i) => {
            const cell = document.createElement('canvas');
            cell.width = W;
            cell.height = H;
            draw(cell.getContext('2d'), t);
            ctx.drawImage(cell, ((i % n) * W) / n + 2, (Math.floor(i / n) * H) / n + 2, W / n - 4, H / n - 4);
        });
    };
    mark.complete ? paint() : (mark.onload = paint);
} else {
    draw(ctx, 0);
    button.onclick = () => { button.remove(); play(0); };
    addEventListener('keydown', (e) => {
        if (e.key === ' ') { e.preventDefault(); button.remove(); playing ? pause() : play(now); }
        if (e.key === 'ArrowLeft') play(now - 2);
        if (e.key === 'ArrowRight') play(now + 2);
        if (e.key === 'f' || e.key === 'F') document.documentElement.requestFullscreen();
    });
    tick();
}
