#!/usr/bin/env node
// Verifies any 120-character https://reify-engine.dev/play/?challenge=1... URL against the shipped WASM32 kernel.
import create from './wasm/reify_multiverse.js';

const DEFAULT_URL = 'https://reify-engine.dev/play/?challenge=1&seed=0x21f1c19d970458ca&s1=cq3t8z&s2=5hqdya4y&s3=1gnwhmqe7&h=706ec1091abd576b';
const inputUrl = process.argv[2] || DEFAULT_URL;
const u = new URL(inputUrl);
const p = u.searchParams;

const seedHex = (p.get('seed') || '').replace(/^0x/i, '');
const expectHash = (p.get('h') || '').replace(/^0x/i, '').toLowerCase();
const shots = ['s1', 's2', 's3'].map((k) => {
  const raw = p.get(k);
  if (!raw) throw new Error(`Missing query parameter ${k}`);
  let v = BigInt(parseInt(raw, 36));
  // Handle large base36 values accurately with BigInt parsing
  v = 0n;
  for (const ch of raw.toLowerCase()) {
    const d = parseInt(ch, 36);
    if (Number.isNaN(d)) throw new Error(`Invalid base36 char in ${k}: ${ch}`);
    v = v * 36n + BigInt(d);
  }
  const pitch = Number(v & 1023n); v >>= 10n;
  const yaw = Number(v & 4095n); v >>= 12n;
  const az = Number(v & 4095n); v >>= 12n;
  const delta = Number(v);
  return { delta, az, yaw, pitch };
});

const seed = BigInt('0x' + seedHex);
const m = await create();
m._reify_init(Number(seed & 0xffffffffn), Number((seed >> 32n) & 0xffffffffn), 4);

let ticks = 0;
shots.forEach((s, k) => {
  while (k > 0 && m._reify_challenge_since() < s.delta && m._reify_challenge_tick() === 1) {
    ticks++;
  }
  m._reify_challenge_fire(s.az, s.yaw, s.pitch);
});
while (m._reify_challenge_tick() === 1) {
  ticks++;
}

const lo = BigInt(m._reify_get_merkle_lo() >>> 0);
const hi = BigInt(m._reify_get_merkle_hi() >>> 0);
const gotHash = ((hi << 32n) | lo).toString(16).padStart(16, '0');
const collapse = [0, 1, 2, 3].map((idx) => (m._reify_challenge_collapse_bp(idx) / 100).toFixed(2) + '%');
const pass = !expectHash || gotHash === expectHash;

console.log(`wasm32_node  url_len=${inputUrl.length} ticks=${ticks} hash=0x${gotHash} expected=0x${expectHash} collapse=[${collapse.join(', ')}] verdict=${pass ? 'PASS' : 'FAIL'}`);
if (!pass) process.exit(1);
