'use strict';
/* layers are cached as screen-sized pictures; only what changes is drawn again */
let view={x:0,y:0,z:1,r:0},W=0,H=0,DPR=1;
const screenC=$('screen'),sx=screenC.getContext('2d',{alpha:false}),overC=$('over'),ox=overC.getContext('2d');
let caches=new Map(),bgC=null,liveC=null,tempC=null,strokeC=null;
let live=null;          /* the stroke under the pen */
let frameAsked=false,moving=null,focusLayer=null;
const images=new Map();

const viewM=()=>{const c=Math.cos(view.r)*view.z,s=Math.sin(view.r)*view.z;return[c,s,-s,c,view.x,view.y]};
const baseM=()=>M.mul([DPR,0,0,DPR,0,0],viewM());
const toWorld=(x,y)=>M.at(M.inv(viewM()),x,y);
const toScreen=(x,y)=>M.at(viewM(),x,y);
const setM=(g,m)=>g.setTransform(m[0],m[1],m[2],m[3],m[4],m[5]);
const reset=g=>{g.setTransform(1,0,0,1,0,0);g.globalAlpha=1;g.globalCompositeOperation='source-over'};
const wipe=c=>{const g=c.getContext('2d');reset(g);g.clearRect(0,0,c.width,c.height);return g};

function resize(){DPR=Math.min(2,window.devicePixelRatio||1);W=innerWidth;H=innerHeight;
  for(const c of[screenC,overC]){c.width=W*DPR;c.height=H*DPR}
  bgC=mk(W*DPR,H*DPR);liveC=mk(W*DPR,H*DPR);tempC=mk(W*DPR,H*DPR);strokeC=mk(W*DPR,H*DPR);caches.clear();if(doc)render()}

/* ---------- items ---------- */
const boundsMemo=new WeakMap();
function textBox(it){const g=strokeC.getContext('2d');g.save();g.font=it.size+'px system-ui,sans-serif';const lines=it.text.split('\n'),w=Math.max(...lines.map(l=>g.measureText(l).width));g.restore();return{w,h:lines.length*it.size*1.25}}
function boundsOf(it){let b=boundsMemo.get(it);if(b)return b;let x0=Infinity,y0=Infinity,x1=-Infinity,y1=-Infinity;const add=(x,y,p)=>{x0=Math.min(x0,x-p);y0=Math.min(y0,y-p);x1=Math.max(x1,x+p);y1=Math.max(y1,y+p)};
  if(it.t==='s'){const br=Object.assign({},BRUSHES[it.b],it.o),pad=it.size*(1+br.tSize+Math.max(0,br.pSize-.5))*(1+br.scatter)*.75+2;for(const p of it.pts)add(p.x,p.y,pad)}
  else if(it.t==='fill')for(const p of it.pts)add(p.x,p.y,1);
  else if(it.t==='dim'){add(it.a.x,it.a.y,30);add(it.b.x,it.b.y,30)}
  else{const s=it.t==='text'?textBox(it):{w:it.w,h:it.h};for(const[u,v]of[[0,0],[s.w,0],[0,s.h],[s.w,s.h]]){const q=M.at(it.m,u,v);add(q.x,q.y,0)}}
  b={x0,y0,x1,y1};boundsMemo.set(it,b);return b}
function unionBounds(list){let b=null;for(const it of list){const q=boundsOf(it);if(!b)b=Object.assign({},q);else{b.x0=Math.min(b.x0,q.x0);b.y0=Math.min(b.y0,q.y0);b.x1=Math.max(b.x1,q.x1);b.y1=Math.max(b.y1,q.y1)}}return b}
function asset(id){let e=images.get(id);if(e)return e.ready?e.img:null;const src=doc.assets[id];if(!src)return null;e={ready:false,img:new Image()};images.set(id,e);
  e.done=new Promise(res=>{e.img.onload=()=>{e.ready=true;res();if(!e.quiet)scheduleRender()};e.img.onerror=res});e.img.src=typeof src==='string'?src:URL.createObjectURL(src);return null}
async function assetsReady(){for(const l of doc.layers)for(const it of l.items)if(it.t==='img'){asset(it.src);const e=images.get(it.src);if(e)await e.done}}
let renderTimer=0;
function scheduleRender(){clearTimeout(renderTimer);renderTimer=setTimeout(render,40)}

function fmtLen(v){const s=SCALES[doc.scale],n=v/CELL*s.v*doc.ratio;if(s.u==='mm')return n>=10000?(n/1000).toFixed(2)+' m':Math.round(n)+' mm';let ft=Math.floor(n+1e-6),inch=Math.round((n-ft)*12);if(inch===12){ft++;inch=0}return ft+' ft '+inch+' in'}
function paintDim(g,it){const a=it.a,b=it.b,ang=Math.atan2(b.y-a.y,b.x-a.x),len=Math.hypot(b.x-a.x,b.y-a.y),h=10;g.strokeStyle=g.fillStyle=it.c||paper().ink;g.lineWidth=1.2;g.save();g.translate(a.x,a.y);g.rotate(ang);
  g.beginPath();g.moveTo(0,0);g.lineTo(len,0);g.moveTo(0,-h);g.lineTo(0,h);g.moveTo(len,-h);g.lineTo(len,h);g.stroke();
  for(const[x,d]of[[0,1],[len,-1]]){g.beginPath();g.moveTo(x,0);g.lineTo(x+d*9,-3.5);g.lineTo(x+d*9,3.5);g.fill()}
  if(Math.abs(ang)>Math.PI/2){g.translate(len/2,0);g.rotate(Math.PI);g.translate(-len/2,0)}g.font='13px system-ui,sans-serif';g.textAlign='center';g.textBaseline='bottom';g.fillText(fmtLen(len),len/2,-4);g.restore()}

/* draw one item on a layer picture; base maps the drawing onto that picture */
function paintItem(g,it,base,buf){reset(g);
  if(it.t==='s'){const br=Object.assign({},BRUSHES[it.b]||BRUSHES.dynamic,it.o),op=it.op,whole=op>=.999&&br.blend==='source-over';
    let total=null;if(br.taper){total=0;for(let i=1;i<it.pts.length;i++)total+=Math.hypot(it.pts[i].x-it.pts[i-1].x,it.pts[i].y-it.pts[i-1].y)}
    if(whole){if(br.erase)g.globalCompositeOperation='destination-out';const s=new Stamper(g,base,it,total);if(br.vector)s.path=new Path2D();for(const p of it.pts)s.add(p);s.flush()}
    else{ /* press at full strength aside, then lay the whole stroke down once */
      const b=boundsOf(it),cs=[M.at(base,b.x0,b.y0),M.at(base,b.x1,b.y0),M.at(base,b.x0,b.y1),M.at(base,b.x1,b.y1)],
        x=clamp(Math.floor(Math.min(...cs.map(p=>p.x))-2),0,buf.width),y=clamp(Math.floor(Math.min(...cs.map(p=>p.y))-2),0,buf.height),w=clamp(Math.ceil(Math.max(...cs.map(p=>p.x))+2),0,buf.width)-x,h=clamp(Math.ceil(Math.max(...cs.map(p=>p.y))+2),0,buf.height)-y;
      if(w<=0||h<=0)return;const bg=buf.getContext('2d');reset(bg);bg.clearRect(x,y,w,h);const s=new Stamper(bg,base,it,total);if(br.vector)s.path=new Path2D();for(const p of it.pts)s.add(p);s.flush();
      reset(g);g.globalAlpha=op;g.globalCompositeOperation=br.erase?'destination-out':br.blend;g.drawImage(buf,x,y,w,h,x,y,w,h)}}
  else{setM(g,base);g.globalAlpha=it.op==null?1:it.op;
    if(it.t==='fill'){g.fillStyle=it.c||paper().ink;g.beginPath();it.pts.forEach((p,i)=>i?g.lineTo(p.x,p.y):g.moveTo(p.x,p.y));g.closePath();g.fill()}
    else if(it.t==='dim')paintDim(g,it);
    else if(it.t==='img'){const im=asset(it.src);if(im){setM(g,M.mul(base,it.m));g.drawImage(im,0,0,it.w,it.h)}}
    else if(it.t==='text'){setM(g,M.mul(base,it.m));g.fillStyle=it.c||paper().ink;g.font=it.size+'px system-ui,sans-serif';g.textBaseline='top';it.text.split('\n').forEach((l,i)=>g.fillText(l,0,i*it.size*1.25))}}
  reset(g)}
function visibleWorld(){const q=[toWorld(0,0),toWorld(W,0),toWorld(0,H),toWorld(W,H)],xs=q.map(p=>p.x),ys=q.map(p=>p.y);return{x0:Math.min(...xs),y0:Math.min(...ys),x1:Math.max(...xs),y1:Math.max(...ys)}}
function cacheOf(layer){let c=caches.get(layer.id);if(!c){c=mk(W*DPR,H*DPR);caches.set(layer.id,c);drawLayer(layer,c)}return c}
function drawLayer(layer,c){const g=wipe(c),base=baseM(),v=visibleWorld();for(const it of layer.items){const b=boundsOf(it);if(b.x1<v.x0||b.x0>v.x1||b.y1<v.y0||b.y0>v.y1)continue;paintItem(g,it,base,strokeC)}}
function redrawLayer(l){const c=caches.get(l.id);if(c)drawLayer(l,c);compose()}
function render(){if(!doc)return;moving=null;caches.clear();drawBackground();compose()}

/* ---------- paper and grids ---------- */
function gridStep(){let s=doc.grid.size;while(s*view.z<12)s*=2;return s}
function vanishing(){if(!doc.grid.vps){const a=toWorld(-W*.25,H*.45),b=toWorld(W*1.25,H*.45),c=toWorld(W/2,H*2.2);doc.grid.vps=[a,b,c]}
  const n=+doc.grid.type.slice(-1);return n===1?[doc.grid.vps[3]||(doc.grid.vps[3]={x:(doc.grid.vps[0].x+doc.grid.vps[1].x)/2,y:doc.grid.vps[0].y})]:doc.grid.vps.slice(0,n)}
function drawGrid(g,base,r,colour){const t=doc.grid.type;if(t==='none')return;const z=M.scaleOf(base)/DPR,s=gridStep(),px=1/z;setM(g,base);g.strokeStyle=g.fillStyle=colour;g.lineWidth=px;
  const hl=()=>{for(let y=Math.floor(r.y0/s)*s;y<=r.y1;y+=s){g.moveTo(r.x0,y);g.lineTo(r.x1,y)}},vl=(d=s)=>{for(let x=Math.floor(r.x0/d)*d;x<=r.x1;x+=d){g.moveTo(x,r.y0);g.lineTo(x,r.y1)}};
  if(t==='dots'){const d=2.4*px;for(let x=Math.floor(r.x0/s)*s;x<=r.x1;x+=s)for(let y=Math.floor(r.y0/s)*s;y<=r.y1;y+=s)g.fillRect(x-d/2,y-d/2,d,d);return}
  g.beginPath();
  if(t==='squares'){vl();hl();g.stroke();g.beginPath();g.lineWidth=2*px;vl(s*5);for(let y=Math.floor(r.y0/(s*5))*s*5;y<=r.y1;y+=s*5){g.moveTo(r.x0,y);g.lineTo(r.x1,y)}}
  else if(t==='lined')hl();
  else if(t==='isometric'||t==='triangle'){if(t==='isometric')vl(s*Math.sqrt(3)/2);else hl();const ang=t==='isometric'?[Math.PI/6,-Math.PI/6]:[Math.PI/3,-Math.PI/3],gap=t==='isometric'?s:2*s;
    for(const a of ang){const m=Math.tan(a),lo=Math.min(r.y0-m*r.x0,r.y0-m*r.x1),hi=Math.max(r.y1-m*r.x0,r.y1-m*r.x1);for(let c=Math.floor(lo/gap)*gap;c<=hi;c+=gap){g.moveTo(r.x0,m*r.x0+c);g.lineTo(r.x1,m*r.x1+c)}}}
  else{const reach=(Math.hypot(r.x1-r.x0,r.y1-r.y0))*6;for(const v of vanishing())for(let i=0;i<48;i++){const a=i/48*TAU;g.moveTo(v.x,v.y);g.lineTo(v.x+Math.cos(a)*reach,v.y+Math.sin(a)*reach)}
    const vs=vanishing();if(vs.length<3){g.stroke();g.beginPath();g.lineWidth=1.6*px;g.moveTo(r.x0,vs[0].y);g.lineTo(r.x1,vs[0].y)}}
  g.stroke()}
function drawBackground(){const g=bgC.getContext('2d');reset(g);g.fillStyle=paper().bg;g.fillRect(0,0,bgC.width,bgC.height);drawGrid(g,baseM(),visibleWorld(),paper().grid);
  const ab=doc.artboard;if(ab){setM(g,baseM());g.strokeStyle='#e0563c';g.lineWidth=1.5/view.z;g.strokeRect(ab.x,ab.y,ab.w,ab.h);g.fillStyle='#e0563c';g.font=(12/view.z)+'px system-ui,sans-serif';g.fillText(ab.name,ab.x,ab.y-6/view.z)}reset(g)}

/* ---------- putting the picture together ---------- */
/* while drawing, only the patch under the pen is put together again */
let patchAll=false,patchRect=null;
function compose(rect){if(rect){if(!patchRect)patchRect=Object.assign({},rect);else{patchRect.x0=Math.min(patchRect.x0,rect.x0);patchRect.y0=Math.min(patchRect.y0,rect.y0);patchRect.x1=Math.max(patchRect.x1,rect.x1);patchRect.y1=Math.max(patchRect.y1,rect.y1)}}else patchAll=true;
  if(frameAsked)return;frameAsked=true;requestAnimationFrame(composeNow)}
function composeNow(){frameAsked=false;if(!doc)return;reset(sx);
  const patch=!patchAll&&patchRect&&!moving?patchRect:null;patchRect=null;patchAll=false;
  const clip=g=>{g.beginPath();g.rect(Math.floor(patch.x0),Math.floor(patch.y0),Math.ceil(patch.x1-patch.x0)+1,Math.ceil(patch.y1-patch.y0)+1);g.clip()};
  if(moving){ /* while two fingers move the page, slide the last picture */
    sx.fillStyle=paper().bg;sx.fillRect(0,0,screenC.width,screenC.height);const d=M.mul(baseM(),M.inv(moving.m));setM(sx,d);sx.drawImage(moving.pic,0,0);reset(sx);drawOverlay();return}
  sx.save();if(patch)clip(sx);sx.drawImage(bgC,0,0);
  for(const l of doc.layers){if(!l.on)continue;let c=cacheOf(l);const alpha=l.op*(focusLayer&&focusLayer!==l.id?.18:1);let over=null;
    if(live&&live.layer===l){const plain=alpha>=.999&&l.blend==='source-over'&&live.parts.every(p=>!p.erase);
      if(plain)over=live.parts;else{const g=tempC.getContext('2d');g.save();reset(g);if(patch)clip(g);g.clearRect(0,0,tempC.width,tempC.height);g.drawImage(c,0,0);for(const part of live.parts){g.globalAlpha=part.it.op;g.globalCompositeOperation=part.erase?'destination-out':part.blend;g.drawImage(part.canvas,0,0)}g.restore();c=tempC}}
    sx.globalAlpha=alpha;sx.globalCompositeOperation=l.blend;sx.drawImage(c,0,0);
    if(over)for(const part of over){sx.globalAlpha=part.it.op;sx.globalCompositeOperation=part.blend;sx.drawImage(part.canvas,0,0)}}
  sx.restore();reset(sx);if(!patch)drawOverlay()}
function startMoving(){if(moving)return;const pic=mk(screenC.width,screenC.height);pic.getContext('2d').drawImage(screenC,0,0);moving={pic,m:baseM()}}
function stopMoving(){if(!moving)return;render();save()}

/* a clean picture of part of the drawing, for thumbnails, filling and export */
function renderArea(box,k,opt={}){const w=(box.x1-box.x0)*k,h=(box.y1-box.y0)*k,out=mk(w,h),g=out.getContext('2d'),base=[k,0,0,k,-box.x0*k,-box.y0*k];
  if(opt.bg){g.fillStyle=paper().bg;g.fillRect(0,0,out.width,out.height)}if(opt.grid)drawGrid(g,base,box,paper().grid);
  const lc=mk(out.width,out.height),buf=mk(out.width,out.height);
  for(const l of doc.layers){if(!l.on)continue;const lg=wipe(lc);for(const it of l.items)paintItem(lg,it,base,buf);reset(g);g.globalAlpha=l.op;g.globalCompositeOperation=l.blend;g.drawImage(lc,0,0)}
  reset(g);return out}
function allItems(){return doc.layers.filter(l=>l.on).flatMap(l=>l.items)}
function makeThumb(){const b=unionBounds(allItems());if(!b)return null;const w=b.x1-b.x0,h=b.y1-b.y0,k=Math.min(240/w,160/h,2);try{return renderArea(b,k,{bg:true}).toDataURL('image/jpeg',.7)}catch(e){return null}}
