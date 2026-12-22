// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Plays the film. `?t=12.5` shows one frame; `?sheet=1.0,2.5,...` shows several side by side.
const canvas = document.getElementById('c'), ctx = canvas.getContext('2d'), button = document.getElementById('start');
const seek = document.getElementById('seek'), full = document.getElementById('full'), stage = document.getElementById('stage');
const query = new URLSearchParams(location.search);
let now = 0, began = 0, playing = false, audio = null, bus = null;

function pause() {
    playing = false;
    button.textContent = 'Play';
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
    button.textContent = 'Pause';
}
function tick() {
    if (playing) {
        now = (performance.now() - began) / 1000;
        if (now >= LENGTH) { now = LENGTH - 0.01; pause(); }
        draw(ctx, now);
        seek.value = now;
    }
    requestAnimationFrame(tick);
}

if (query.has('t') || query.has('sheet')) {
    document.getElementById('bar').remove();
    canvas.style.maxHeight = '100%';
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
    onerror = (m, f, l) => document.body.append(`${m} ${f}:${l}`);
    paint();
    document.fonts.load('500 50px "Inter Tight"').finally(paint);
} else {
    // the opening frame is nearly empty, so the still before the first play is the one that names the film
    const still = () => { if (!playing) draw(ctx, now || 39); };
    still();
    renderer.domElement.addEventListener('webglcontextrestored', () => requestAnimationFrame(() => { if (!playing) draw(ctx, now || 39); }));
    document.fonts.load('500 50px "Inter Tight"').finally(still);
    const toggle = () => (playing ? pause() : play(now));
    button.onclick = canvas.onclick = toggle;
    seek.oninput = () => { pause(); now = Number(seek.value); draw(ctx, now); };
    full.onclick = () => stage.requestFullscreen?.().then(() => screen.orientation?.lock?.('landscape')).catch(() => {});
    if (!stage.requestFullscreen) full.remove();
    addEventListener('keydown', (e) => {
        if (e.target.tagName === 'INPUT' || (e.target.tagName === 'BUTTON' && e.key === ' ')) return;
        if (e.key === ' ') { e.preventDefault(); toggle(); }
        if (e.key === 'ArrowLeft') play(now - 2);
        if (e.key === 'ArrowRight') play(now + 2);
        if (e.key === 'f') full.click();
    });
    tick();
}
