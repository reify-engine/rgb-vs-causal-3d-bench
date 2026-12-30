// Same 16 randomized challenge runs as src/challenge_cli.cpp, executed on the shipped WASM32 binary.
import create from './wasm/reify_multiverse.js';

const m = await create(), M = (1n << 64n) - 1n;
let st = 0x52455041524954n;
const next = () => {
  st = (st + 0x9E3779B97F4A7C15n) & M;
  let z = st;
  z = ((z ^ (z >> 30n)) * 0xBF58476D1CE4E5B9n) & M;
  z = ((z ^ (z >> 27n)) * 0x94D049BB133111EBn) & M;
  return z ^ (z >> 31n);
};
const R = (a, b) => a + Number((next() >> 33n) % BigInt(b - a + 1));
const hx = (lo, hi) => ((BigInt(hi >>> 0) << 32n) | BigInt(lo >>> 0)).toString(16).padStart(16, '0');

for (let c = 0; c < 16; c++) {
  const seed = next();
  m._reify_init(Number(seed & 0xFFFFFFFFn), Number(seed >> 32n), 4);
  for (let k = 0; k < 3; k++) {
    const d = k ? R(20, 240) : 0, az = R(0, 4095), yaw = R(900, 3200), pitch = R(120, 480);
    while (k && m._reify_challenge_since() < d && m._reify_challenge_tick() === 1);
    m._reify_challenge_fire(az, yaw, pitch);
  }
  while (m._reify_challenge_tick() === 1);
  console.log([
    seed.toString(16).padStart(16, '0'),
    hx(m._reify_get_merkle_lo(), m._reify_get_merkle_hi()),
    ...[0, 1, 2, 3].map((u) => `${hx(m._reify_get_hash_lo(u), m._reify_get_hash_hi(u))}:${m._reify_challenge_collapse_bp(u)}`)
  ].join(' '));
}
