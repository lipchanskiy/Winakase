// winakase's QR codes against npm's own generator, module by module: node tools/test/qr.js
const base=require('path').dirname(process.execPath)+'/node_modules/npm/node_modules/qrcode-terminal/vendor/QRCode/';
const QR=require(base+'index.js'), L=require(base+'QRErrorCorrectLevel.js').L;
const exe=process.argv[2]||'build/winakase.exe';
const {execFileSync}=require('child_process');
let bad=0,n=0; const versions=new Set();
for(const len of [1,17,18,32,53,78,106,107,134,154,192,193,230,231,271,272,321,367,425]){
  let t=''; for(let i=0;i<len;i++) t+=String.fromCharCode(33+(i*7+len)%90); t=t.replace(/["\\]/g,'x');
  for(const m of [0,1,2,3,4,5,6,7]){
    if(len>60 && m!==len%8) continue;
    const rows=execFileSync(exe,['--own','omarchy-network-qr','--text',t,String(m)]).toString().trim().split('\n').slice(4,-4).map(r=>r.slice(4,-4));
    const q=new QR((rows.length-17)/4,L); q.addData(t); q.makeImpl(false,m);
    const theirs=q.modules.map(r=>r.map(x=>x?1:0).join('')); versions.add((rows.length-17)/4);
    n++; if(theirs.join()!==rows.join()){bad++; console.log('differs',len,m);}
  }}
const a=execFileSync(exe,['--own','omarchy-network-qr','--text','hello','-1']).toString().trim().split('\n');
process.exitCode=bad?1:0;
console.log(n,'codes compared,',bad,'differ; versions',[...versions].join(' '),'; auto rows',a.length);
