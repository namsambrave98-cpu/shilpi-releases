'use strict';
/* reading a .procreate file: a zip with a binary property list and picture tiles for each layer */
function zipOpen(buf){const u=new Uint8Array(buf),v=new DataView(buf);let e=u.length-22;while(e>=0&&v.getUint32(e,true)!==0x06054b50)e--;if(e<0)throw new Error('This is not a zip file');
  let count=v.getUint16(e+10,true),off=v.getUint32(e+16,true);
  if((count===0xffff||off===0xffffffff)&&e>=20&&v.getUint32(e-20,true)===0x07064b50){const z=Number(v.getBigUint64(e-12,true));count=Number(v.getBigUint64(z+32,true));off=Number(v.getBigUint64(z+48,true))}
  const files=new Map(),td=new TextDecoder();
  for(let i=0;i<count;i++){if(v.getUint32(off,true)!==0x02014b50)break;const method=v.getUint16(off+10,true);let csize=v.getUint32(off+20,true),usize=v.getUint32(off+24,true),local=v.getUint32(off+42,true);const nl=v.getUint16(off+28,true),xl=v.getUint16(off+30,true),cl=v.getUint16(off+32,true),name=td.decode(u.subarray(off+46,off+46+nl));
    let x=off+46+nl;const end=x+xl;while(x+4<=end){const id=v.getUint16(x,true),len=v.getUint16(x+2,true);if(id===1){let q=x+4;const big=()=>{const n=Number(v.getBigUint64(q,true));q+=8;return n};if(usize===0xffffffff)usize=big();if(csize===0xffffffff)csize=big();if(local===0xffffffff)local=big()}x+=4+len}
    files.set(name,{method,csize,local});off+=46+nl+xl+cl}
  const read=async name=>{const f=files.get(name);if(!f)return null;const start=f.local+30+v.getUint16(f.local+26,true)+v.getUint16(f.local+28,true),data=u.subarray(start,start+f.csize);
    if(f.method===0)return data;if(f.method!==8)throw new Error('Unsupported zip compression');return new Uint8Array(await new Response(new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw'))).arrayBuffer())};
  return{names:[...files.keys()],read}}

function bplist(u){const v=new DataView(u.buffer,u.byteOffset,u.byteLength),n=u.length;if(String.fromCharCode(...u.subarray(0,6))!=='bplist')throw new Error('Unreadable drawing data');
  const int=(o,s)=>{let r=0;for(let i=0;i<s;i++)r=r*256+u[o+i];return r},os=u[n-26],rs=u[n-25],count=int(n-24,8),top=int(n-16,8),table=int(n-8,8),memo=new Map();
  function obj(i){if(memo.has(i))return memo.get(i);let o=int(table+i*os,os);const m=u[o]>>4;let l=u[o]&15;o++;let r;
    const size=()=>{if(l===15){const s=1<<(u[o]&15);l=int(o+1,s);o+=1+s}};
    if(m===0)r=l===9?true:l===8?false:null;
    else if(m===1){const s=1<<l;r=s===8?Number(v.getBigInt64(o)):int(o,s)}
    else if(m===2)r=l===2?v.getFloat32(o):v.getFloat64(o);
    else if(m===3)r=v.getFloat64(o);
    else if(m===4){size();r=u.subarray(o,o+l)}
    else if(m===5){size();r=new TextDecoder().decode(u.subarray(o,o+l))}
    else if(m===6){size();r=new TextDecoder('utf-16be').decode(u.subarray(o,o+l*2))}
    else if(m===8)r={uid:int(o,l+1)};
    else if(m===10||m===12){size();r=[];memo.set(i,r);for(let k=0;k<l;k++)r.push(obj(int(o+k*rs,rs)));return r}
    else if(m===13){size();r={};memo.set(i,r);for(let k=0;k<l;k++)r[obj(int(o+k*rs,rs))]=obj(int(o+(l+k)*rs,rs));return r}
    memo.set(i,r);return r}
  return obj(top)}

/* LZ4 as Apple wraps it: bv41 packed block, bv4- plain block, bv4$ end */
function lz4Block(src,i,end,out,o){while(i<end){const token=src[i++];let lit=token>>4;if(lit===15){let b;do{b=src[i++];lit+=b}while(b===255)}while(lit--)out[o++]=src[i++];if(i>=end)break;
    const dist=src[i]|src[i+1]<<8;i+=2;let len=(token&15);if(len===15){let b;do{b=src[i++];len+=b}while(b===255)}len+=4;let m=o-dist;if(!dist||m<0)throw new Error('Damaged tile');while(len--)out[o++]=out[m++]}return o}
function lz4Apple(src,max){const out=new Uint8Array(max),v=new DataView(src.buffer,src.byteOffset,src.byteLength);let i=0,o=0;
  while(i+4<=src.length){const tag=String.fromCharCode(src[i],src[i+1],src[i+2],src[i+3]);i+=4;
    if(tag==='bv4$')break;if(tag==='bv41'){const c=v.getUint32(i+4,true);i+=8;o=lz4Block(src,i,i+c,out,o);i+=c}else if(tag==='bv4-'){const n=v.getUint32(i,true);i+=4;out.set(src.subarray(i,i+n),o);o+=n;i+=n}else throw new Error('Unknown tile packing')}
  return out.subarray(0,o)}

/* LZO1X, written from the published description of the stream */
function lzo1x(src,max){const out=new Uint8Array(max);let i=0,o=0,state=0,t=src[0];
  const lits=n=>{while(n--)out[o++]=src[i++]};
  const ext=base=>{let n=0;while(src[i]===0){n+=255;i++;if(i>=src.length)throw new Error('Damaged tile')}return n+base+src[i++]};
  if(t>17){i++;const n=t-17;lits(n);state=n<4?n:4}
  for(;;){if(i>=src.length)throw new Error('Damaged tile');t=src[i++];let dist,len,s;
    if(t<16){if(state===0){let n=t||ext(15);lits(n+3);state=4;continue}
      const hb=src[i++];s=t&3;dist=(hb<<2)+(t>>2)+1;len=2;if(state===4){dist+=2048;len=3}}
    else if(t<32){len=(t&7)||ext(7);len+=2;const w=src[i]|src[i+1]<<8;i+=2;s=w&3;dist=16384+((t&8)<<11)+(w>>2);if(dist===16384)break}
    else if(t<64){len=(t&31)||ext(31);len+=2;const w=src[i]|src[i+1]<<8;i+=2;s=w&3;dist=(w>>2)+1}
    else{const hb=src[i++];s=t&3;dist=(hb<<3)+((t>>2)&7)+1;len=t<128?3+((t>>5)&1):5+((t>>5)&3)}
    let m=o-dist;if(m<0||o+len>max)throw new Error('Damaged tile');while(len--)out[o++]=out[m++];
    lits(s);state=s}
  return out.subarray(0,o)}

const PC_BLEND={0:'source-over',1:'multiply',2:'screen',3:'lighter',4:'lighten',5:'exclusion',6:'difference',9:'color-dodge',10:'color-burn',11:'overlay',12:'hard-light',13:'color',14:'luminosity',15:'hue',16:'saturation',17:'soft-light',19:'darken'};

async function readProcreate(buf,progress=()=>{}){const zip=zipOpen(buf),raw=await zip.read('Document.archive');if(!raw)throw new Error('No drawing found inside this file');
  const root=bplist(raw),O=root.$objects,deref=x=>x&&typeof x==='object'&&'uid' in x?(x.uid===0?null:O[x.uid]):x,docu=deref(root.$top.root),list=x=>{const a=deref(x);return a&&a['NS.objects']?a['NS.objects'].map(deref):[]};
  const dims=String(deref(docu.size)).match(/-?[\d.]+/g).map(Number),W0=Math.round(dims[0]),H0=Math.round(dims[1]),ts=deref(docu.tileSize)||256,warnings=new Set();
  if(!(W0>0&&H0>0)||W0*H0>6.7e7)throw new Error('This canvas is too large to open here');
  const layers=[];const walk=(items,group)=>{for(const l of items){if(!l)continue;if(l.children){walk(list(l.children),{op:group.op*(l.opacity==null?1:deref(l.opacity)),hidden:group.hidden||!!deref(l.isHidden!=null?l.isHidden:l.hidden),name:group.name+(deref(l.name)||'Group')+' / '});continue}layers.push({l,group})}};
  walk(list(docu.layers),{op:1,hidden:false,name:''});
  const scale=Math.min(1,4096/Math.max(W0,H0)),out=[];let done=0;
  /* the list runs from the top layer down */
  for(const{l,group}of layers.reverse()){const uuid=deref(l.UUID),full=mk(W0,H0),g=full.getContext('2d');let tiles=0;
    for(const name of zip.names){if(!name.startsWith(uuid+'/'))continue;const m=name.slice(uuid.length+1).match(/^(\d+)~(\d+)\.(chunk|lz4)$/);if(!m)continue;
      const col=+m[1],row=+m[2],w=Math.min(ts,W0-col*ts),hh=Math.min(ts,H0-row*ts);if(w<=0||hh<=0)continue;
      try{const data=await zip.read(name),px=m[3]==='lz4'?lz4Apple(data,w*hh*4):lzo1x(data,w*hh*4);if(px.length!==w*hh*4){warnings.add('Some tiles use a colour depth that cannot be read yet');continue}
        const img=g.createImageData(w,hh),d=img.data;for(let k=0;k<px.length;k+=4){const a=px[k+3];if(a){const f=255/a;d[k]=px[k]*f;d[k+1]=px[k+1]*f;d[k+2]=px[k+2]*f;d[k+3]=a}}
        /* tiles are stored bottom row first */
        const flip=mk(w,hh);flip.getContext('2d').putImageData(img,0,0);g.setTransform(1,0,0,-1,0,H0);g.drawImage(flip,col*ts,row*ts);g.setTransform(1,0,0,1,0,0);tiles++}
      catch(e){warnings.add('Some tiles could not be read')}}
    const mode=deref(l.extendedBlend)!=null?deref(l.extendedBlend):(deref(l.blend)||0);if(!(mode in PC_BLEND))warnings.add('A blend mode was shown as Normal');
    if(deref(l.mask))warnings.add('Layer masks are not applied yet');if(deref(l.clipped))warnings.add('Clipping masks are not applied yet');
    let c=full;if(scale<1){c=mk(W0*scale,H0*scale);c.getContext('2d').drawImage(full,0,0,c.width,c.height)}
    const hidden=deref(l.hidden!=null?l.hidden:l.isHidden);
    out.push({name:group.name+(deref(l.name)||'Layer '+(done+1)),op:group.op*(l.opacity==null?1:deref(l.opacity)),on:!(hidden||group.hidden),blend:PC_BLEND[mode]||'source-over',canvas:c,tiles});
    progress(++done,layers.length)}
  if(scale<1)warnings.add('The canvas was reduced to 4096 pixels');
  /* turn the pile the way the file's own preview shows it */
  const turns=[[0,false],[1,false],[2,false],[3,false],[0,true],[1,true],[2,true],[3,true]];let best=null;
  const thumb=await zip.read('QuickLook/Thumbnail.png');
  if(thumb&&out.some(l=>l.tiles)){const tb=await createImageBitmap(new Blob([thumb],{type:'image/png'}));
    const pile=mk(out[0].canvas.width,out[0].canvas.height),pg=pile.getContext('2d');for(const l of out)if(l.on){pg.globalAlpha=l.op;pg.globalCompositeOperation=l.blend;pg.drawImage(l.canvas,0,0)}
    const N=48,sig=(src,turn,mirror,w,h0)=>{const c=mk(N,N),g=c.getContext('2d',{willReadFrequently:true});g.fillStyle='#fff';g.fillRect(0,0,N,N);g.translate(N/2,N/2);g.rotate(turn*Math.PI/2);if(mirror)g.scale(-1,1);const sw=turn%2?N:N,sh=N;g.drawImage(src,-sw/2,-sh/2,sw,sh);return g.getImageData(0,0,N,N).data};
    const want=sig(tb,0,false),aspect=tb.width/tb.height;
    for(const[turn,mirror]of turns){const w=turn%2?pile.height:pile.width,hh=turn%2?pile.width:pile.height;if(Math.abs(w/hh-aspect)>.08*aspect)continue;const got=sig(pile,turn,mirror);let err=0;for(let k=0;k<got.length;k+=4)err+=Math.abs(got[k]-want[k])+Math.abs(got[k+1]-want[k+1])+Math.abs(got[k+2]-want[k+2]);if(!best||err<best.err)best={turn,mirror,err}}}
  if(best&&(best.turn||best.mirror))for(const l of out){const s=l.canvas,c=mk(best.turn%2?s.height:s.width,best.turn%2?s.width:s.height),g=c.getContext('2d');g.translate(c.width/2,c.height/2);g.rotate(best.turn*Math.PI/2);if(best.mirror)g.scale(-1,1);g.drawImage(s,-s.width/2,-s.height/2);l.canvas=c}
  return{layers:out,width:out.length?out[0].canvas.width:W0,height:out.length?out[0].canvas.height:H0,warnings:[...warnings]}}
