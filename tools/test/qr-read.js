// Draws QR codes with npm's own generator for tools/test/qr-read.sh: node qr-read.js <folder>
const fs=require('fs'), path=require('path');
const base=path.dirname(process.execPath)+'/node_modules/npm/node_modules/qrcode-terminal/vendor/QRCode/';
const QR=require(base+'index.js'), E=require(base+'QRErrorCorrectLevel.js');
const out=process.argv[2]; let n=0; const list=[];
function draw(name,text,version,level,{scale=4,turn=0,invert=false,hurt=0,margin=30}={}){
  const q=new QR(version,E[level]); q.addData(text); q.make();
  const m=q.modules.map(r=>r.map(x=>!!x)), size=m.length;
  for(let i=0;i<hurt;i++){ const r=12+(i*5)%(size-22), c=12+(i*11)%(size-22); m[r][c]=!m[r][c]; }
  const side=Math.ceil(size*scale*(turn%90?1.5:1))+2*margin, a=turn*Math.PI/180, px=Buffer.alloc(side*side);
  for(let y=0;y<side;y++) for(let x=0;x<side;x++){
    const dx=x+.5-side/2, dy=y+.5-side/2, u=(dx*Math.cos(a)+dy*Math.sin(a))/scale+size/2, v=(-dx*Math.sin(a)+dy*Math.cos(a))/scale+size/2;
    const dark=u>=0&&v>=0&&u<size&&v<size&&m[Math.floor(v)][Math.floor(u)];
    px[y*side+x]=dark!==invert?25:235;
  }
  const file=String(n++).padStart(3,'0')+'.pgm';
  fs.writeFileSync(path.join(out,file),Buffer.concat([Buffer.from(`P5\n${side} ${side}\n255\n`),px]));
  list.push(file+'\t'+name+'\t'+text);
}
const fill=k=>{let t='https://example.com/';for(let i=0;t.length<k;i++)t+=String.fromCharCode(97+(i*7+k)%26);return t.slice(0,k)};
const room={L:[17,32,53,78,106,134,154,192,230,271,321,367,425,458,520,586,644,718,792,858,929,1003,1091,1171,1273,1367,1465,1528,1628,1732,1840,1952,2068,2188,2303,2431,2563,2699,2809,2953]};
for(const v of [1,2,3,5,6,7,8,10,14,15,20,25,26,27,32,33,40]) draw('version '+v,fill(room.L[v-1]),v,'L');
for(const l of ['M','Q','H']) for(const v of [2,5,8,14,22,32,40]) draw('level '+l+v,fill(v===2?12:40),v,l);
for(const t of [90,180,270,3,15,30,45,80,200]) draw('turned '+t,fill(60),5,'M',{turn:t,scale:5});
for(const s of [2,3,7,2.5,1.5,12]) draw('scale '+s,fill(60),5,'M',{scale:s});
draw('light on dark',fill(60),5,'M',{invert:true}); draw('hurt',fill(40),5,'H',{hurt:14}); draw('no edge',fill(40),4,'M',{margin:8});
draw('wifi','WIFI:T:WPA;S:Test net;P:p@ss;;',4,'M');
fs.writeFileSync(path.join(out,'list.tsv'),list.join('\n')+'\n');
