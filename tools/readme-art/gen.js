// Generates the README artwork (banner, stat tiles, Stage effect previews) in the DJMalachite style.
// Usage: node tools/readme-art/gen.js <repo root> <fonts folder>
// The fonts folder holds the DJMalachite design system's woff2 files (Fredoka, Saira, Saira Condensed,
// JetBrains Mono; all SIL OFL 1.1). They are embedded in the SVGs, so GitHub shows the brand type.
const fs = require('fs'), path = require('path');
const ROOT = process.argv[2];
const OUT = path.join(ROOT, 'docs', 'readme');
fs.mkdirSync(OUT, { recursive: true });
const FONTS = process.argv[3];
if (!ROOT || !FONTS) { console.error('usage: node gen.js <repo root> <fonts folder>'); process.exit(1); }

// ---------- tokens ----------
const T = {
  void: '#0b001e', night: '#16002d', plum: '#1b0034', raised: '#2b004f', glow: '#35005b', hex: '#8d00d0',
  violet: '#7021f8', magenta: '#fe13d1', cyan: '#2ffef8', blue: '#4982f3', indigo: '#4258e5', lilac: '#bb7fdb', ice: '#82a6d6',
  ink: '#ffffff', muted: '#cdbbf0', subtle: '#a68fd6', line: 'rgba(187,127,219,0.28)',
};
const STACK = {
  display: "Fredoka, 'Baloo 2', system-ui, sans-serif",
  label: "'Saira Condensed', 'Arial Narrow', sans-serif",
  sans: "Saira, system-ui, sans-serif",
  mono: "'JetBrains Mono', ui-monospace, monospace",
};
function face(family, weight, file) {
  const b64 = fs.readFileSync(path.join(FONTS, file)).toString('base64');
  return `@font-face{font-family:'${family}';font-weight:${weight};src:url(data:font/woff2;base64,${b64}) format('woff2')}`;
}
const esc = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');

// ---------- reference maths from previews/stage-effects.html ----------
const html = fs.readFileSync(path.join(ROOT, 'previews', 'stage-effects.html'), 'utf8');
let src = html.slice(html.indexOf('/* ---------- maths'), html.indexOf('/* ---------- drawing'));
function patch(a, b) {
  const n = src.split(a).length - 1;
  if (n !== 1) throw new Error(`patch "${a}" matched ${n} times`);
  src = src.replace(a, b);
}
// Make every effect loop seamlessly, and keep flashing slow enough to be safe in an auto-playing image.
patch('at(pos*.5+t*.03)', 'at(pos*.5+t*DRIFT)');
patch('h=hash(cell+.37,c),h2=hash(cell+.37,c-1)', 'h=hash(cell+.37,c%4),h2=hash(cell+.37,(c+3)%4)');
patch('at(hash(cell,c+7))', 'at(hash(cell,c%4+7))');
patch('ph=B*(2*p+6*p**3)', 'ph=B*(2*p+6*p**3)/7');
patch('sc(at(hash(k,3)),.03+.97*v)', 'sc(at(hash(k%4,3)),.03+.97*v)');
const lib = new Function('DRIFT_REF', `let DRIFT=0;${src};return {FX,rate,setDrift:d=>{DRIFT=d}};`)();
const FX = Object.fromEntries(lib.FX.map(f => [f.id, f]));
const BASE = [.13, .04, .2];
const cl = x => Math.min(1, Math.max(0, x));
const toHex = c => '#' + c.map(v => Math.round(cl(v) * 255).toString(16).padStart(2, '0')).join('');

function strip(n) {
  const L = [];
  for (let i = 0; i < n; i++) L.push({ i, n, u: i / (n - 1), x: i / (n - 1), y: .5, seg: Math.floor(i / (n / 4)), segN: 4, sp: (i % (n / 4)) / (n / 4 - 1), asp: 6, ring: false });
  return L;
}
function params(fx, over = {}) {
  const P = {}; for (const p of fx.params) P[p.k] = p.v; return Object.assign(P, over);
}
// One <animate> per LED. Frames sampled evenly over dur; runs of equal values are dropped via keyTimes.
function animateFor(fx, P, led, dur, frames, mode) {
  const vals = [];
  for (let f = 0; f < frames; f++) {
    const t = mode === 'discrete' ? (f + .5) * dur / frames : f * dur / frames;
    const c = fx.f(led, t, P);
    vals.push(toHex([Math.max(c[0], BASE[0]), Math.max(c[1], BASE[1]), Math.max(c[2], BASE[2])]));
  }
  let kv = [], kt = [];
  if (mode === 'discrete') {
    for (let f = 0; f < frames; f++) if (f === 0 || vals[f] !== vals[f - 1]) { kv.push(vals[f]); kt.push(f / frames); }
  } else {
    vals.push(vals[0]);
    for (let f = 0; f <= frames; f++) {
      if (f > 0 && f < frames && vals[f] === vals[f - 1] && vals[f] === vals[f + 1]) continue;
      kv.push(vals[f]); kt.push(f / frames);
    }
  }
  const first = vals[0];
  if (kv.length === 1) return { first, anim: '' };
  const kts = kt.map(x => +x.toFixed(4)).join(';');
  return { first, anim: `<animate attributeName="fill" dur="${dur.toFixed(4)}s" repeatCount="indefinite" calcMode="${mode}" values="${kv.join(';')}" keyTimes="${kts}"/>`, vals };
}
function ledRow(fx, P, n, x0, y0, pitch, size, dur, fps, mode, stillT) {
  const L = strip(n), frames = Math.round(dur * fps);
  let live = '', still = '';
  for (const led of L) {
    const x = (x0 + led.i * pitch).toFixed(1);
    const a = animateFor(fx, P, led, dur, frames, mode);
    const s = fx.f(led, stillT, P);
    live += `<rect x="${x}" y="${y0}" width="${size}" height="${size}" rx="4" fill="${a.first}">${a.anim}</rect>`;
    still += `<rect x="${x}" y="${y0}" width="${size}" height="${size}" rx="4" fill="${toHex([Math.max(s[0], BASE[0]), Math.max(s[1], BASE[1]), Math.max(s[2], BASE[2])])}"/>`;
  }
  return { live, still };
}
const GLOW = `<filter id="glow" x="-20%" y="-150%" width="140%" height="400%"><feGaussianBlur stdDeviation="4" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>`;
const MOTION = `.still{display:none}@media (prefers-reduced-motion: reduce){.live{display:none}.still{display:inline}}`;

// ---------- hex lattice ----------
function hexPath(cx, cy, r) {
  let d = '';
  for (let k = 0; k < 6; k++) { const a = Math.PI / 180 * (60 * k - 90); d += (k ? 'L' : 'M') + (cx + r * Math.cos(a)).toFixed(1) + ' ' + (cy + r * Math.sin(a)).toFixed(1); }
  return d + 'Z';
}
function lattice(x0, x1, y0, y1, r, fade) {
  const w = Math.sqrt(3) * r, h = 1.5 * r; let out = '';
  for (let row = -1; y0 + row * h < y1 + r; row++) {
    for (let col = -1; x0 + col * w < x1 + w; col++) {
      const cx = x0 + col * w + (row % 2 ? w / 2 : 0), cy = y0 + row * h;
      const o = fade(cx, cy); if (o <= 0.04) continue;
      out += `<path d="${hexPath(cx, cy, r - 1.5)}" opacity="${o.toFixed(2)}"/>`;
    }
  }
  return out;
}

// ---------- banner ----------
function banner() {
  const W = 1200, H = 440, slabX = 660, bandY = 356;
  const fonts = face('Fredoka', 600, 'Fredoka-600.woff2') + face('Saira Condensed', 800, 'SairaCondensed-800.woff2') + face('Saira', 400, 'Saira-400.woff2') + face('Saira', 600, 'Saira-600.woff2');
  const hx = lattice(slabX, W, 0, bandY, 34, (x, y) => {
    const d = Math.hypot((W - x) / 540, y / 360); return Math.min(.9, 1.15 - d);
  });
  const hx2 = lattice(0, 300, 0, bandY, 34, (x, y) => {
    const d = Math.hypot(x / 260, (bandY - y) / 200); return Math.min(.35, .55 - d * .6);
  });
  const tubes = [
    ['violet', 700, 40, 460, 40], ['magenta', 790, 100, 320, 56], ['cyan', 660, 176, 230, 24], ['blue', 920, 176, 280, 24],
    ['lilac', 740, 266, 220, 40], ['magenta', 990, 266, 170, 24], ['violet', 880, 330, 260, 24],
  ].map(([c, x, y, w, h]) => `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${h / 2}" fill="${T[c]}"/>`).join('');
  // LED strip along the bottom: Phaser in mirrored wings, palette fixed so it loops on one wave cycle.
  lib.setDrift(0);
  const fx = FX.phaser, P = params(fx), period = 1 / lib.rate(P.speed);
  const n = 48, pitch = (W - 96) / n, size = pitch - 6;
  const row = ledRow(fx, P, n, 48 + 3, bandY + 28, pitch, +size.toFixed(1), period * 2, 15, 'linear', period * .3);
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-labelledby="t d">
<title id="t">OpenRGB Sequencer</title><desc id="d">A Vixen 3 style timeline light sequencer for OpenRGB. Neon lasers and a honeycomb over deep plum, with an LED strip running a phaser wave.</desc>
<style>${fonts}
.eb{font-family:${STACK.label};font-weight:800;font-size:30px;letter-spacing:.02em;fill:${T.ink}}
.nm{font-family:${STACK.display};font-weight:600;font-size:92px;letter-spacing:-.01em;fill:${T.ink}}
.tg{font-family:${STACK.sans};font-weight:400;font-size:22px;fill:${T.muted}}
.by{font-family:${STACK.sans};font-weight:600;font-size:16px;letter-spacing:.02em;fill:${T.subtle}}
.wm{font-family:${STACK.display};font-weight:600;font-size:18px;fill:${T.ink}}
.hx path{fill:none;stroke:${T.hex};stroke-width:2}
${MOTION}</style>
<defs>
<clipPath id="card"><rect width="${W}" height="${H}" rx="14"/></clipPath>
<clipPath id="slab"><rect x="${slabX}" y="0" width="${W - slabX}" height="${bandY}"/></clipPath>
<radialGradient id="halo" cx="0.26" cy="0.42" r="0.5"><stop offset="0" stop-color="${T.glow}"/><stop offset="1" stop-color="${T.void}" stop-opacity="0"/></radialGradient>
<linearGradient id="rule" x1="0" x2="1"><stop offset="0" stop-color="${T.magenta}"/><stop offset=".55" stop-color="${T.ink}"/><stop offset="1" stop-color="${T.blue}"/></linearGradient>
${GLOW}
<filter id="tglow" x="-10%" y="-60%" width="120%" height="220%"><feGaussianBlur stdDeviation="6" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>
</defs>
<g clip-path="url(#card)">
<rect width="${W}" height="${H}" fill="${T.void}"/>
<rect width="${W}" height="${bandY}" fill="url(#halo)"/>
<g class="hx">${hx2}</g>
<g clip-path="url(#slab)">
<rect x="${slabX}" y="0" width="${W - slabX}" height="${bandY}" fill="${T.plum}"/>
<g class="hx">${hx}</g>
<g transform="rotate(-35 ${slabX + 270} 180)" filter="url(#tglow)" opacity=".95">${tubes}</g>
</g>
<rect x="0" y="${bandY - 1.5}" width="${W}" height="3" fill="url(#rule)"/>
<text class="eb" x="56" y="92">OPENRGB PLUGIN</text>
<text class="nm" x="52" y="186">OpenRGB</text>
<text class="nm" x="52" y="272">Sequencer</text>
<text class="tg" x="56" y="318">Vixen 3 style light shows for your RGB gear.</text>
<g filter="url(#glow)"><g class="live">${row.live}</g><g class="still">${row.still}</g></g>
</g>
</svg>`;
}

// ---------- stat tiles ----------
function stats() {
  const W = 1200, gap = 24, n = 4, tw = (W - gap * (n - 1)) / n, th = 168;
  const fonts = face('Saira Condensed', 700, 'SairaCondensed-700.woff2') + face('JetBrains Mono', 600, 'JetBrainsMono-600.woff2') + face('Saira', 400, 'Saira-400.woff2');
  const tiles = [
    { label: 'Vixen effects ported', value: '47', unit: '/58', meta: 'The other 11 drive DMX fixtures', pct: 47 / 58 },
    { label: 'Stage effects', value: '8', unit: '', meta: 'Locked to the beat grid' },
    { label: 'Layer mixing filters', value: '9', unit: '', meta: 'The same nine as Vixen 3' },
    { label: 'Fastest frame time', value: '16', unit: 'ms', meta: '62.5 fps, rendered and output' },
  ];
  const body = tiles.map((t, i) => {
    const x = i * (tw + gap);
    const bar = t.pct ? `<rect x="${x + 22}" y="${th - 26}" width="${tw - 44}" height="6" rx="3" fill="${T.void}"/><rect x="${x + 22}" y="${th - 26}" width="${((tw - 44) * t.pct).toFixed(1)}" height="6" rx="3" fill="url(#fill)"/>` : '';
    return `<rect x="${x + .5}" y=".5" width="${tw - 1}" height="${th - 1}" rx="14" fill="${T.raised}" stroke="${T.line}"/>
<text class="lb" x="${x + 22}" y="40">${esc(t.label.toUpperCase())}</text>
<text class="vl" x="${x + 22}" y="98">${t.value}<tspan class="un" dx="4">${t.unit}</tspan></text>
<text class="mt" x="${x + 22}" y="${t.pct ? 128 : 140}">${esc(t.meta)}</text>${bar}`;
  }).join('\n');
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${th}" width="${W}" height="${th}" role="img" aria-labelledby="t">
<title id="t">47 of Vixen's 58 effects ported, 8 Stage effects, 9 layer mixing filters, frames as fast as 16 ms.</title>
<style>${fonts}
.lb{font-family:${STACK.label};font-weight:700;font-size:17px;letter-spacing:.08em;fill:${T.muted}}
.vl{font-family:${STACK.mono};font-weight:600;font-size:50px;fill:${T.ink}}
.un{font-size:24px;fill:${T.subtle}}
.mt{font-family:${STACK.sans};font-weight:400;font-size:16px;fill:${T.subtle}}</style>
<defs><linearGradient id="fill" x1="0" x2="1"><stop offset="0" stop-color="${T.violet}"/><stop offset="1" stop-color="${T.cyan}"/></linearGradient></defs>
${body}
</svg>`;
}

// ---------- Stage effects ----------
function stage() {
  const W = 1200, gap = 24, cw = (W - gap) / 2, ch = 150, n = 24;
  const fonts = face('Saira', 600, 'Saira-600.woff2') + face('Saira', 400, 'Saira-400.woff2') + face('Saira Condensed', 700, 'SairaCondensed-700.woff2');
  const bpm = 128, beat = 60 / bpm;
  const rate = lib.rate;
  const items = [
    { id: 'phaser', name: 'Phaser', desc: 'A wave rolling through the LEDs, mirrored in wings', tag: 'CHASE', P: {}, dur: 8 / rate(45), fps: 12, mode: 'linear', drift: rate(45) / 8 },
    { id: 'wings', name: 'Wing chase', desc: 'A hard-edged chase on the beat, out from the centre', tag: 'CHASE', P: {}, dur: 16 * beat, fps: bpm / 60 * 2 * 2 / 2, mode: 'discrete' },
    { id: 'shuffle', name: 'Shuffle chase', desc: 'Every block flashes once a cycle, in random order', tag: 'CHASE', P: {}, dur: 8, fps: 20, mode: 'linear' },
    { id: 'bump', name: 'Colour bump', desc: 'Steps through the colours on the beat, cascading', tag: 'CHASE', P: {}, dur: 4 * beat, fps: 24, mode: 'linear' },
    { id: 'build', name: 'Build and drop', desc: 'A build that fills out from the centre, a blackout, a hit', tag: 'HIT', P: {}, dur: 9.5, fps: 20, mode: 'discrete' },
    { id: 'blinder', name: 'Blinder hit', desc: 'White hits cooling through amber to red', tag: 'HIT', P: { pat: 1 }, dur: 4 * beat, fps: 24, mode: 'linear' },
    { id: 'fan', name: 'Fan rays', desc: 'Narrow beams fanning open and closed', tag: 'HIT', P: {}, dur: 2 / rate(40), fps: 20, mode: 'linear' },
    { id: 'burst', name: 'Centre burst', desc: 'Rings bursting out from the centre', tag: 'HIT', P: {}, dur: 4 / (rate(40) * .6), fps: 15, mode: 'linear' },
  ];
  let live = '', still = '', cards = '';
  items.forEach((it, i) => {
    const col = i % 2, row = Math.floor(i / 2), x = col * (cw + gap), y = row * (ch + gap);
    const fx = FX[it.id]; lib.setDrift(it.drift || 0);
    const P = params(fx, it.P);
    const pitch = (cw - 48) / n, size = +(pitch - 5).toFixed(1);
    const r = ledRow(fx, P, n, x + 24 + 2.5, y + ch - 24 - size, pitch, size, it.dur, it.fps, it.mode, it.dur * .37);
    live += r.live; still += r.still;
    cards += `<rect x="${x + .5}" y="${y + .5}" width="${cw - 1}" height="${ch - 1}" rx="14" fill="${T.raised}" stroke="${T.line}"/>
<text class="nm" x="${x + 24}" y="${y + 44}">${esc(it.name)}</text>
<text class="tg" x="${x + cw - 24}" y="${y + 42}" text-anchor="end">${it.tag}</text>
<text class="ds" x="${x + 24}" y="${y + 74}">${esc(it.desc)}</text>`;
  });
  const H = 4 * ch + 3 * gap;
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-labelledby="t">
<title id="t">The eight Stage effects, each previewed on a 24-LED strip at 128 BPM: Phaser, Wing chase, Shuffle chase, Colour bump, Build and drop, Blinder hit, Fan rays and Centre burst.</title>
<style>${fonts}
.nm{font-family:${STACK.sans};font-weight:600;font-size:24px;fill:${T.ink}}
.ds{font-family:${STACK.sans};font-weight:400;font-size:18px;fill:${T.muted}}
.tg{font-family:${STACK.label};font-weight:700;font-size:14px;letter-spacing:.08em;fill:${T.subtle}}
${MOTION}</style>
<defs>${GLOW}</defs>
${cards}
<g filter="url(#glow)"><g class="live">${live}</g><g class="still">${still}</g></g>
</svg>`;
}

for (const [name, fn] of [['banner.svg', banner], ['stats.svg', stats], ['stage-effects.svg', stage]]) {
  const s = fn(); fs.writeFileSync(path.join(OUT, name), s);
  console.log(name, (s.length / 1024).toFixed(1) + ' KB');
}
