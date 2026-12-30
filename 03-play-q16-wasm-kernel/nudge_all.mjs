import create from './wasm/reify_multiverse.js';
const m=await create();const hx=(l,h)=>((BigInt(h>>>0)<<32n)|BigInt(l>>>0)).toString(16).padStart(16,'0');
function run(seed,s){m._reify_init(Number(seed&0xffffffffn),Number(seed>>32n),4);let t=0;s.forEach((x,k)=>{while(k&&m._reify_challenge_since()<x[0]&&m._reify_challenge_tick()===1)t++;m._reify_challenge_fire(x[1],x[2],x[3]);});while(m._reify_challenge_tick()===1)t++;return{t,h:hx(m._reify_get_merkle_lo(),m._reify_get_merkle_hi()),bp:[0,1,2,3].map(u=>m._reify_challenge_collapse_bp(u)/100)};}
const pack=s=>(((s[0]*4096+s[1])*4096+s[2])*1024+s[3]).toString(36);
const seed=0x21f1c19d970458can,s=[[0,1223,3102,125],[104,1362,1539,76],[240,788,2117,188]];const r=run(seed,s);
console.log(JSON.stringify(r),`https://reify-engine.dev/play/?challenge=1&seed=0x21f1c19d970458ca&s1=${pack(s[0])}&s2=${pack(s[1])}&s3=${pack(s[2])}&h=${r.h}`);
const b=[[0,183,1840,211],[25,220,2147,210],[240,905,2548,31]];const base=run(seed,b);let same=0,n=0,drops=[];
for(let k=0;k<3;k++)for(const f of[1,2,3])for(const d of[-1,1]){const c=b.map(x=>[...x]);c[k][f]+=d;const q=run(seed,c);n++;if(q.h===base.h)same++;drops.push(Math.min(...q.bp));}
console.log('base',JSON.stringify(base),'one-unit nudges',n,'same hash',same,'weakest',drops.sort((a,b)=>a-b).join(' '));
