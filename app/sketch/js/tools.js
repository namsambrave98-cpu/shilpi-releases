'use strict';
/* what the pen, fingers, mouse and keys do */
const sel=new Set();let selLayer=null;
let act=null,gesture=null,holdTimer=0,lastPen=-1e9,penSeen=false,spaceDown=false,hover=null;
const touches=new Map(),rate=[];
const slotTool=()=>prefs.tool||prefs.slots[prefs.slot];
let forcedTool=null;
const curTool=()=>forcedTool||slotTool();
const curColour=()=>prefs.colour||paper().ink;
/* short messages rise at the bottom and leave by themselves */
let sayTimer=0,penInfo='',penShown=0;
const say=t=>{const s=$('status');s.textContent=t;s.classList.add('show');clearTimeout(sayTimer);sayTimer=setTimeout(()=>s.classList.remove('show'),Math.max(2400,t.length*55))};
const fingersDraw=()=>prefs.finger==='draw'||(prefs.finger==='auto'&&!penSeen);

function pen(e){let p=.5,t=0,a=null;
  if(e.pointerType==='pen'){p=e.pressure||.5;p=Math.pow(p,Math.pow(2,prefs.curve));
    let tx=e.tiltX||0,ty=e.tiltY||0;
    if(tx||ty){const x=Math.tan(clamp(tx,-85,85)*Math.PI/180),y=Math.tan(clamp(ty,-85,85)*Math.PI/180);t=clamp((Math.atan(Math.hypot(x,y))*180/Math.PI-12)/50,0,1);a=Math.atan2(y,x)+view.r*-1}
    else if(e.altitudeAngle!=null&&e.altitudeAngle<1.5){t=clamp((90-e.altitudeAngle*180/Math.PI-12)/50,0,1);a=e.azimuthAngle-view.r}}
  return{p,t,a}}
/* what the pen is sending, shown in Canvas and pen only */
function report(e){const now=performance.now();if(e.pointerType!=='pen'){if(!penSeen)penInfo=(e.pointerType==='touch'?'Finger':'Mouse')+' · no pen seen yet'}else{rate.push(now);while(rate[0]<now-1000)rate.shift();
    penInfo='Pressure '+e.pressure.toFixed(2)+' · tilt '+(e.tiltX||0)+'°, '+(e.tiltY||0)+'° · '+rate.length+' points a second'+(e.buttons&32?' · eraser end':'')+(e.buttons&2?' · side button':'')}
  if(now-penShown>200){const t=document.getElementById('pentest');if(t){t.textContent=penInfo;penShown=now}}}

/* ---------- snapping ---------- */
function snap(p){if(!doc.snap)return{x:p.x,y:p.y,hit:null};const tol=14/view.z;let best=null,d=tol;
  const tryPt=(x,y,h)=>{const k=Math.hypot(x-p.x,y-p.y);if(k<d){d=k;best={x,y,hit:h}}};
  for(const l of doc.layers){if(!l.on)continue;for(const it of l.items){if(it.t==='dim'){tryPt(it.a.x,it.a.y,'end');tryPt(it.b.x,it.b.y,'end')}else if(it.t==='s'&&BRUSHES[it.b]&&!BRUSHES[it.b].erase){const k=it.corners||[it.pts[0],it.pts[it.pts.length-1]];for(const q of k)tryPt(q.x,q.y,'end')}}}
  if(best)return best;
  const t=doc.grid.type,s=gridStep();
  if(t==='dots'||t==='squares')tryPt(Math.round(p.x/s)*s,Math.round(p.y/s)*s,'grid');
  else if(t==='lined')tryPt(p.x,Math.round(p.y/s)*s,'grid');
  else if(t==='isometric'){const dx=s*Math.sqrt(3)/2,i=Math.round(p.x/dx),off=(Math.abs(i)%2)?s/2:0;tryPt(i*dx,Math.round((p.y-off)/s)*s+off,'grid')}
  else if(t==='triangle'){const j=Math.round(p.y/s),dx=2*s/Math.sqrt(3),off=(Math.abs(j)%2)?dx/2:0;tryPt(Math.round((p.x-off)/dx)*dx+off,j*s,'grid')}
  return best||{x:p.x,y:p.y,hit:null}}
function perspectiveSnap(a,b){if(!doc.snap||!doc.grid.type.startsWith('persp'))return b;const vs=vanishing(),dirs=vs.map(v=>Math.atan2(v.y-a.y,v.x-a.x));dirs.push(Math.PI/2);if(vs.length===1)dirs.push(0);
  const want=Math.atan2(b.y-a.y,b.x-a.x);let best=null,bd=.14;for(const d of dirs){let diff=Math.abs(Math.atan2(Math.sin(want-d),Math.cos(want-d)));if(diff>Math.PI/2)diff=Math.PI-diff;if(diff<bd){bd=diff;best=d}}
  if(best==null)return b;const k=(b.x-a.x)*Math.cos(best)+(b.y-a.y)*Math.sin(best);return{x:a.x+Math.cos(best)*k,y:a.y+Math.sin(best)*k,hit:'vp'}}

/* ---------- shapes ---------- */
function sample(a,b){const n=Math.max(2,Math.ceil(Math.hypot(b.x-a.x,b.y-a.y)/4)),out=[];for(let i=0;i<=n;i++)out.push({x:a.x+(b.x-a.x)*i/n,y:a.y+(b.y-a.y)*i/n,p:.5,t:0});return out}
function poly(c){let out=[];for(let i=0;i<c.length-1;i++)out=out.concat(sample(c[i],c[i+1]).slice(i?1:0));return out}
function ellipsePts(cx,cy,rx,ry,a0=0,a1=TAU){const n=Math.max(24,Math.ceil((rx+ry)*Math.abs(a1-a0)/8)),out=[];for(let i=0;i<=n;i++){const t=a0+(a1-a0)*i/n;out.push({x:cx+Math.cos(t)*rx,y:cy+Math.sin(t)*ry,p:.5,t:0})}return out}
function shapeOf(kind,a,b){if(kind==='line'||kind==='dim')return{pts:sample(a,b),corners:[a,b],label:fmtLen(Math.hypot(b.x-a.x,b.y-a.y))};
  if(kind==='box'){const c=[a,{x:b.x,y:a.y},b,{x:a.x,y:b.y}];return{pts:poly([...c,a]),corners:c,label:fmtLen(Math.abs(b.x-a.x))+' × '+fmtLen(Math.abs(b.y-a.y))}}
  const cx=(a.x+b.x)/2,cy=(a.y+b.y)/2,rx=Math.abs(b.x-a.x)/2,ry=Math.abs(b.y-a.y)/2;return{pts:ellipsePts(cx,cy,rx,ry),corners:[{x:cx,y:cy}],label:fmtLen(rx*2)+' × '+fmtLen(ry*2)}}
function rdp(a,eps){if(a.length<3)return a.slice();const f=a[0],l=a[a.length-1],dx=l.x-f.x,dy=l.y-f.y,L=Math.hypot(dx,dy);let m=0,k=0;for(let i=1;i<a.length-1;i++){const d=L?Math.abs(dy*a[i].x-dx*a[i].y+l.x*f.y-l.y*f.x)/L:Math.hypot(a[i].x-f.x,a[i].y-f.y);if(d>m){m=d;k=i}}
  return m>eps?rdp(a.slice(0,k+1),eps).slice(0,-1).concat(rdp(a.slice(k),eps)):[f,l]}
function circleFit(a){const f=a[0],m=a[a.length>>1],l=a[a.length-1],d=2*(f.x*(m.y-l.y)+m.x*(l.y-f.y)+l.x*(f.y-m.y));if(Math.abs(d)<1e-6)return null;const q=p=>p.x*p.x+p.y*p.y,
  x=(q(f)*(m.y-l.y)+q(m)*(l.y-f.y)+q(l)*(f.y-m.y))/d,y=(q(f)*(l.x-m.x)+q(m)*(f.x-l.x)+q(l)*(m.x-f.x))/d,r=Math.hypot(f.x-x,f.y-y);let err=0;for(const p of a)err+=Math.abs(Math.hypot(p.x-x,p.y-y)-r);return{x,y,r,err:err/a.length,m,f,l}}
function recognise(a){const f=a[0],l=a[a.length-1];let x0=Infinity,y0=Infinity,x1=-Infinity,y1=-Infinity,L=0;for(let i=0;i<a.length;i++){const p=a[i];x0=Math.min(x0,p.x);y0=Math.min(y0,p.y);x1=Math.max(x1,p.x);y1=Math.max(y1,p.y);if(i)L+=Math.hypot(p.x-a[i-1].x,p.y-a[i-1].y)}
  const chord=Math.hypot(l.x-f.x,l.y-f.y),diag=Math.hypot(x1-x0,y1-y0);if(diag<8)return null;
  if(chord>L*.94){const s=snap(f);return shapeOf('line',s,perspectiveSnap(s,snap(l)))}
  if(chord<diag*.3&&L>diag*1.8){const cx=(x0+x1)/2,cy=(y0+y1)/2,rx=(x1-x0)/2||1,ry=(y1-y0)/2||1;let er=0;for(const p of a)er+=Math.abs(Math.hypot((p.x-cx)/rx,(p.y-cy)/ry)-1);er/=a.length;
    let k=0,far=0;a.forEach((p,i)=>{const d=Math.hypot(p.x-f.x,p.y-f.y);if(d>far){far=d;k=i}});
    let c=rdp(a.slice(0,k+1),diag*.07).slice(0,-1).concat(rdp(a.slice(k),diag*.07));c.pop();
    /* the start often lies in the middle of a side: drop corners that hardly turn */
    c=c.filter((p,i)=>{const q=c[(i+c.length-1)%c.length],n=c[(i+1)%c.length];let t=Math.atan2(n.y-p.y,n.x-p.x)-Math.atan2(p.y-q.y,p.x-q.x);return Math.abs(Math.atan2(Math.sin(t),Math.cos(t)))>.45});
    if(c.length===3)return{pts:poly([...c,c[0]]),corners:c,label:'triangle'};
    if(c.length===4&&er>.05){const axis=c.every((p,i)=>{const n=c[(i+1)%4],ang=Math.abs(Math.atan2(n.y-p.y,n.x-p.x))%(Math.PI/2);return Math.min(ang,Math.PI/2-ang)<.17});
      return axis?shapeOf('box',snap({x:x0,y:y0}),snap({x:x1,y:y1})):{pts:poly([...c,c[0]]),corners:c,label:'four sides'}}
    if(er<.13){const round=Math.abs(rx-ry)<(rx+ry)*.07,r=(rx+ry)/2;return shapeOf('ellipse',{x:cx-(round?r:rx),y:cy-(round?r:ry)},{x:cx+(round?r:rx),y:cy+(round?r:ry)})}
    return null}
  const c=circleFit(a);
  if(c&&c.err<c.r*.05&&c.r<diag*3){const an=p=>Math.atan2(p.y-c.y,p.x-c.x),norm=v=>(v%TAU+TAU)%TAU,a0=an(f),mid=norm(an(c.m)-a0),end=norm(an(l)-a0),a1=mid<end?a0+end:a0+end-TAU;return{pts:ellipsePts(c.x,c.y,c.r,c.r,a0,a1),corners:[f,l,{x:c.x,y:c.y}],label:'arc'}}
  const v=rdp(a,diag*.05);if(v.length<=6)return{pts:poly(v),corners:v,label:(v.length-1)+' straight sides'};return null}

/* ---------- shape guides ---------- */
function guideLocal(p){const g=doc.guide,c=Math.cos(-g.rot),s=Math.sin(-g.rot),dx=p.x-g.cx,dy=p.y-g.cy;return{x:dx*c-dy*s,y:dx*s+dy*c}}
function guideWorld(u){const g=doc.guide,c=Math.cos(g.rot),s=Math.sin(g.rot);return{x:g.cx+u.x*c-u.y*s,y:g.cy+u.x*s+u.y*c}}
function onGuide(p){const g=doc.guide,u=guideLocal(p),rx=g.w/2,ry=g.h/2;let q;
  if(g.type==='line')q={x:u.x,y:0};
  else if(g.type==='ellipse'){const a=Math.atan2(u.y/ry,u.x/rx);q={x:Math.cos(a)*rx,y:Math.sin(a)*ry}}
  else{const x=clamp(u.x,-rx,rx),y=clamp(u.y,-ry,ry),dx=rx-Math.abs(x),dy=ry-Math.abs(y);q=dx<dy?{x:Math.sign(x||1)*rx,y}:{x,y:Math.sign(y||1)*ry}}
  return guideWorld(q)}
function guideHandles(){const g=doc.guide;return{move:{x:g.cx,y:g.cy},size:guideWorld({x:g.w/2,y:g.type==='line'?0:g.h/2}),turn:guideWorld({x:0,y:(g.type==='line'?0:-g.h/2)-44/view.z})}}
function setGuide(type){if(!type){doc.guide=null}else{const c=toWorld(W/2,H/2),s=Math.min(W,H)*.45/view.z;doc.guide={type,cx:c.x,cy:c.y,w:s,h:type==='ellipse'?s:s*.65,rot:-view.r}}drawOverlay();save()}

/* ---------- symmetry ---------- */
function symCopies(){const s=doc.sym,c=s.c||{x:0,y:0},out=[M.id];
  if(s.mode==='v'||s.mode==='quad')out.push(M.about(c.x,c.y,-1,1,0));
  if(s.mode==='h'||s.mode==='quad')out.push(M.about(c.x,c.y,1,-1,0));
  if(s.mode==='quad')out.push(M.about(c.x,c.y,-1,-1,0));
  if(s.mode==='radial')for(let i=1;i<s.n;i++)out.push(M.about(c.x,c.y,1,1,i*TAU/s.n));
  return out}
function transformItem(it,T){const k=M.scaleOf(T),f=p=>Object.assign({},p,M.at(T,p.x,p.y)),n=Object.assign({},it,{id:nid()});
  if(it.t==='s'){const turn=Math.atan2(T[1],T[0]);n.pts=it.pts.map(p=>{const q=f(p);if(q.a!=null)q.a+=turn;return q});if(it.corners)n.corners=it.corners.map(f);n.size=it.size*k}
  else if(it.t==='fill')n.pts=it.pts.map(f);else if(it.t==='dim'){n.a=f(it.a);n.b=f(it.b)}else n.m=M.mul(T,it.m);
  return n}

/* ---------- adding things ---------- */
function addItems(items,layer=activeLayer(),under=false){changeItems([{layer,items:under?items.concat(layer.items):layer.items.concat(items)}]);
  const c=caches.get(layer.id);if(c&&!under){const g=c.getContext('2d');for(const it of items)paintItem(g,it,baseM(),strokeC);compose()}else redrawLayer(layer)}
function writable(){const l=activeLayer();if(!l.on){say('This layer is hidden. Show it in Layers.');return null}if(l.lock){say('This layer is locked. Unlock it in Layers.');return null}return l}

/* ---------- drawing with a brush ---------- */
function startStroke(e,tool,w){const layer=writable();if(!layer){act=null;return}const br=brushOf(tool),pr=pen(e),copies=symCopies();
  const o=Object.assign({},prefs.brush[tool]);delete o.size;delete o.op;delete o.sm;
  const item={id:nid(),t:'s',b:tool,o,c:br.erase?null:prefs.colour,size:br.size,op:br.op,pts:[]};
  wipe(liveC);
  act.mode='draw';act.br=br;act.item=item;act.layer=layer;act.copies=copies;act.stampers=copies.map(m=>new Stamper(liveC.getContext('2d'),baseM(),item,null));
  act.guided=false;if(doc.guide){const q=onGuide(w);if(Math.hypot(q.x-w.x,q.y-w.y)<30/view.z)act.guided=true}
  live={layer,parts:[{canvas:liveC,it:item,erase:br.erase,blend:br.blend}]};
  const s=act.guided?onGuide(w):w;act.smooth={x:s.x,y:s.y,p:pr.p};act.t0=performance.now();act.v=0;push({x:s.x,y:s.y,p:pr.p,t:pr.t,a:pr.a,v:0});act.shown=true;compose();arm()}
function patchAround(a,b){const br=act.br,pad=(act.item.size*(1+br.tSize*(b.t||0)+br.scatter+Math.max(0,br.pSize-.5))*.8+4)*(br.screen?1/view.z:1),out={x0:1e9,y0:1e9,x1:-1e9,y1:-1e9};
  for(const m of act.copies)for(const q of[a,b]){const w=M.at(m,q.x,q.y),s=toScreen(w.x,w.y),r=pad*view.z;out.x0=Math.min(out.x0,(s.x-r)*DPR);out.y0=Math.min(out.y0,(s.y-r)*DPR);out.x1=Math.max(out.x1,(s.x+r)*DPR);out.y1=Math.max(out.y1,(s.y+r)*DPR)}
  return out}
function push(q){const before=act.item.pts[act.item.pts.length-1]||q;act.item.pts.push(q);if(act.shown)compose(patchAround(before,q));act.stampers.forEach((s,i)=>{const m=act.copies[i];s.add(i?Object.assign({},q,M.at(m,q.x,q.y)):q)})}
function strokeTo(e){if(act.done)return;let w=toWorld(e.clientX,e.clientY);if(act.guided)w=onGuide(w);const pr=pen(e),s=act.smooth,sm=act.br.sm,k=1-Math.min(.94,sm/106),a=act.item.pts,l=a[a.length-1],t=e.timeStamp||performance.now();
  s.x+=(w.x-s.x)*k;s.y+=(w.y-s.y)*k;s.p+=(pr.p-s.p)*.55;
  const d=Math.hypot(s.x-l.x,s.y-l.y);if(d*view.z<.7)return;
  const speed=d*view.z/Math.max(4,t-(act.tl||t-8));act.tl=t;act.v+=(Math.min(3,speed)-act.v)*.25;
  const n=Math.max(1,Math.ceil(d/(6/Math.max(.25,view.z))));
  for(let i=1;i<=n;i++){const f=i/n;const q={x:l.x+(s.x-l.x)*f,y:l.y+(s.y-l.y)*f,p:l.p+(s.p-l.p)*f,t:pr.t,a:pr.a,v:act.v};push(act.guided?Object.assign(q,onGuide(q)):q)}}
function arm(){clearTimeout(holdTimer);holdTimer=setTimeout(()=>{if(!act||act.mode!=='draw'||act.item.pts.length<6||act.guided||act.br.erase)return;
  const s=recognise(act.item.pts);if(!s)return;act.done=true;act.item.pts=s.pts;act.item.corners=s.corners;wipe(liveC);
  act.copies.forEach(m=>{const st=new Stamper(liveC.getContext('2d'),baseM(),act.item,null);for(const p of s.pts)st.add(Object.assign({},p,M.at(m,p.x,p.y)))});say('Tidied · '+s.label);compose()},600)}
function endStroke(){const it=act.item,layer=act.layer;live=null;
  if(act.br.slice){slice(it,layer);compose();return}
  const items=act.copies.map((m,i)=>{if(!i)return it;const c=transformItem(it,m);c.id=it.id;return c});
  addItems(items,layer)}
function slice(cut,layer){const reach=cut.size/2,out=[];let hits=0;
  for(const it of layer.items){if(it.t!=='s'&&it.t!=='fill'){out.push(it);continue}
    const near=p=>cut.pts.some(c=>Math.hypot(p.x-c.x,p.y-c.y)<reach+(it.t==='s'?it.size/2:0));
    if(!it.pts.some(near)){out.push(it);continue}hits++;if(it.t==='fill')continue;
    let run=[];const flush=()=>{if(run.length>1){const n=Object.assign({},it,{id:nid(),pts:run});delete n.corners;out.push(n)}run=[]};
    for(const p of it.pts){if(near(p))flush();else run.push(p)}flush()}
  if(hits){changeItems([{layer,items:out}]);redrawLayer(layer)}}

/* ---------- selection ---------- */
function inside(p,poly){let c=false;for(let i=0,j=poly.length-1;i<poly.length;j=i++){const a=poly[i],b=poly[j];if((a.y>p.y)!==(b.y>p.y)&&p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)c=!c}return c}
function hitItem(it,w){const tol=8/view.z;if(it.t==='s')return it.pts.some(p=>Math.hypot(p.x-w.x,p.y-w.y)<it.size/2+tol);
  if(it.t==='fill')return inside(w,it.pts);const b=boundsOf(it);return w.x>=b.x0&&w.x<=b.x1&&w.y>=b.y0&&w.y<=b.y1}
function pickAt(w,toggle){const l=activeLayer();if(!toggle)sel.clear();for(let i=l.items.length-1;i>=0;i--){const it=l.items[i];if(it.t==='s'&&BRUSHES[it.b]&&BRUSHES[it.b].erase)continue;if(hitItem(it,w)){if(sel.has(it))sel.delete(it);else sel.add(it);break}}selLayer=l;drawOverlay()}
function lasso(pts){sel.clear();const l=activeLayer();selLayer=l;
  for(const it of l.items){if(it.t==='s'&&BRUSHES[it.b]&&BRUSHES[it.b].erase)continue;
    if(it.pts){if(it.pts.filter(p=>inside(p,pts)).length>it.pts.length*.6)sel.add(it)}else{const b=boundsOf(it);if(inside({x:(b.x0+b.x1)/2,y:(b.y0+b.y1)/2},pts))sel.add(it)}}
  drawOverlay()}
function replaceSel(fn){if(!sel.size)return;const l=selLayer,map=new Map();for(const it of sel)map.set(it,fn(it));changeItems([{layer:l,items:l.items.map(i=>map.get(i)||i)}]);sel.clear();for(const n of map.values())sel.add(n);redrawLayer(l);drawOverlay()}
function selAction(a){if(!sel.size)return;const l=selLayer,b=unionBounds([...sel]),cx=(b.x0+b.x1)/2,cy=(b.y0+b.y1)/2;
  if(a==='del'){changeItems([{layer:l,items:l.items.filter(i=>!sel.has(i))}]);sel.clear();redrawLayer(l)}
  else if(a==='copy'){const add=[...sel].map(i=>transformItem(i,M.move(24/view.z,24/view.z)));changeItems([{layer:l,items:l.items.concat(add)}]);sel.clear();add.forEach(i=>sel.add(i));redrawLayer(l)}
  else if(a==='fliph')replaceSel(i=>transformItem(i,M.about(cx,cy,-1,1,0)));
  else if(a==='flipv')replaceSel(i=>transformItem(i,M.about(cx,cy,1,-1,0)));
  else if(a==='colour')replaceSel(i=>Object.assign({},i,{id:i.id,c:curColour()}));
  else if(a==='layer'){const nl={id:nid(),name:'From selection',on:true,lock:false,op:1,blend:'source-over',items:[...sel]};changeLayers(()=>{const at=doc.layers.indexOf(l);l.items=l.items.filter(i=>!sel.has(i));doc.layers.splice(at+1,0,nl);doc.active=nl.id});selLayer=nl;render();refreshPanels()}
  else if(a==='object'){const c=[...sel].filter(i=>i.t!=='img').map(i=>transformItem(i,M.move(-cx,-cy)));if(c.length){prefs.objects.push({name:'My object '+(prefs.objects.length+1),items:c});save();say('Saved to the Library')}}
  else if(a==='done')sel.clear();
  drawOverlay()}
function selHandles(){const b=unionBounds([...sel]),pad=8/view.z,x0=b.x0-pad,y0=b.y0-pad,x1=b.x1+pad,y1=b.y1+pad;return{box:{x0,y0,x1,y1},corners:[{x:x0,y:y0},{x:x1,y:y0},{x:x1,y:y1},{x:x0,y:y1}],turn:{x:(x0+x1)/2,y:y0-34/view.z}}}
function beginTransform(kind,w,corner){const h=selHandles(),b=h.box,cx=(b.x0+b.x1)/2,cy=(b.y0+b.y1)/2,l=selLayer;
  const ghost=mk(W*DPR,H*DPR),g=ghost.getContext('2d');for(const it of sel)paintItem(g,it,baseM(),strokeC);
  const full=l.items;l.items=full.filter(i=>!sel.has(i));redrawLayer(l);l.items=full;
  act.mode='xform';act.kind=kind;act.ghost=ghost;act.T=M.id;act.c=kind==='scale'?h.corners[(corner+2)%4]:{x:cx,y:cy};act.from=w;drawOverlay()}
function moveTransform(w){const c=act.c,f=act.from;
  if(act.kind==='move')act.T=M.move(w.x-f.x,w.y-f.y);
  else if(act.kind==='scale'){const k=clamp(Math.hypot(w.x-c.x,w.y-c.y)/(Math.hypot(f.x-c.x,f.y-c.y)||1),.05,20);act.T=M.about(c.x,c.y,k,k,0)}
  else{let a=Math.atan2(w.y-c.y,w.x-c.x)-Math.atan2(f.y-c.y,f.x-c.x);const step=Math.PI/12,near=Math.round(a/step)*step;if(doc.snap&&Math.abs(a-near)<.05)a=near;act.T=M.about(c.x,c.y,1,1,a);say('Turned '+Math.round(a*180/Math.PI)+'°')}
  drawOverlay()}

/* ---------- area fill and bucket ---------- */
function areaText(pts){let a=0;for(let i=0;i<pts.length;i++){const p=pts[i],q=pts[(i+1)%pts.length];a+=p.x*q.y-q.x*p.y}a=Math.abs(a)/2;const s=SCALES[doc.scale],u=a/(CELL*CELL)*(s.v*doc.ratio)**2;return s.u==='mm'?(u/1e6).toFixed(2)+' m²':u.toFixed(1)+' sq ft'}
function bucket(x,y){const layer=writable();if(!layer)return;const w=screenC.width,h=screenC.height,c=mk(w,h),g=c.getContext('2d',{willReadFrequently:true});
  for(const l of doc.layers){if(!l.on)continue;g.globalAlpha=l.op;g.drawImage(cacheOf(l),0,0)}
  const d=g.getImageData(0,0,w,h).data,px=Math.round(x*DPR),py=Math.round(y*DPR),seed=(py*w+px)*4,want=[d[seed],d[seed+1],d[seed+2],d[seed+3]],mask=new Uint8Array(w*h),stack=[py*w+px];
  const same=i=>Math.abs(d[i*4+3]-want[3])<70&&(want[3]<30||Math.abs(d[i*4]-want[0])+Math.abs(d[i*4+1]-want[1])+Math.abs(d[i*4+2]-want[2])<90);
  let x0=w,y0=h,x1=0,y1=0,edge=false;
  while(stack.length){const i=stack.pop();if(mask[i]||!same(i))continue;let ix=i%w,iy=(i-ix)/w;let L=ix,R=ix;while(L>0&&!mask[iy*w+L-1]&&same(iy*w+L-1))L--;while(R<w-1&&!mask[iy*w+R+1]&&same(iy*w+R+1))R++;
    if(L===0||R===w-1||iy===0||iy===h-1)edge=true;x0=Math.min(x0,L);x1=Math.max(x1,R);y0=Math.min(y0,iy);y1=Math.max(y1,iy);
    for(let k=L;k<=R;k++){mask[iy*w+k]=1;if(iy>0&&!mask[(iy-1)*w+k])stack.push((iy-1)*w+k);if(iy<h-1&&!mask[(iy+1)*w+k])stack.push((iy+1)*w+k)}}
  if(x1<x0)return;if(edge&&want[3]<30){say('That area is not closed on screen. Close the gap or zoom out, then try again.');return}
  x0=Math.max(0,x0-2);y0=Math.max(0,y0-2);x1=Math.min(w-1,x1+2);y1=Math.min(h-1,y1+2);const bw=x1-x0+1,bh=y1-y0+1,out=mk(bw,bh),og=out.getContext('2d'),img=og.createImageData(bw,bh),hex=curColour(),rgb=[1,3,5].map(i=>parseInt(hex.slice(i,i+2),16));
  for(let j=0;j<bh;j++)for(let i=0;i<bw;i++){const a=x0+i,b=y0+j,k=b*w+a;let on=mask[k];if(!on)for(const[u,v]of[[1,0],[-1,0],[0,1],[0,-1],[2,0],[0,2],[-2,0],[0,-2]]){if(a+u>=0&&a+u<w&&b+v>=0&&b+v<h&&mask[(b+v)*w+a+u]){on=1;break}}
    if(on){const o=(j*bw+i)*4;img.data[o]=rgb[0];img.data[o+1]=rgb[1];img.data[o+2]=rgb[2];img.data[o+3]=255}}
  og.putImageData(img,0,0);const id='a'+nid();doc.assets[id]=out.toDataURL('image/png');
  const inv=M.inv(baseM()),m=M.mul(inv,M.move(x0,y0));images.set(id,{ready:true,img:out,done:Promise.resolve()});
  addItems([{id:nid(),t:'img',src:id,w:bw,h:bh,m,op:brushOf('bucket').op}],layer,true)}

/* ---------- text ---------- */
let textAt=null;
function askText(x,y,w,existing){const t=$('textin');const size=existing?existing.size:brushOf('text').size*2.4/view.z;textAt={w,size,existing,layer:activeLayer()};t.value=existing?existing.text:'';t.style.left=clamp(x,8,W-250)+'px';t.style.top=clamp(y,8,H-110)+'px';t.hidden=false;setTimeout(()=>t.focus(),40)}
function placeText(){const t=$('textin');if(t.hidden)return;const v=t.value.trim(),a=textAt;t.hidden=true;textAt=null;if(!a)return;
  if(a.existing){const l=a.layer,items=v?l.items.map(i=>i===a.existing?Object.assign({},i,{text:v,id:i.id}):i):l.items.filter(i=>i!==a.existing);changeItems([{layer:l,items}]);redrawLayer(l)}
  else if(v){const m=M.mul(M.move(a.w.x,a.w.y),M.about(0,0,1,1,-view.r));addItems([{id:nid(),t:'text',text:v,m,size:a.size,c:prefs.colour,op:1}],a.layer)}}

/* ---------- colour from the picture ---------- */
function eyedrop(x,y){const d=sx.getImageData(Math.round(x*DPR),Math.round(y*DPR),1,1).data,hex='#'+[d[0],d[1],d[2]].map(v=>v.toString(16).padStart(2,'0')).join('');setColour(hex);say('Picked '+hex)}

/* ---------- pointer ---------- */
function down(e){e.preventDefault();closePopover();closeColour();$('hint').hidden=true;if(document.activeElement===$('textin'))$('textin').blur();try{overC.setPointerCapture(e.pointerId)}catch(x){}
  if(e.pointerType==='pen'){penSeen=true;lastPen=performance.now();if(gesture){gesture=null;touches.clear();stopMoving()}if(act&&act.touch)cancelAct()}
  report(e);
  if(e.pointerType==='touch'){if(act&&!act.touch)return;if(performance.now()-lastPen<400)return;
    touches.set(e.pointerId,{x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY});
    if(touches.size>=2){if(act)cancelAct();startGesture();return}
    if(!fingersDraw()){act={mode:'pan',id:e.pointerId,touch:true,x:e.clientX,y:e.clientY};startMoving();return}}
  if(act)return;
  if(e.button===1||spaceDown||(e.button===2&&e.pointerType==='mouse')){act={mode:'pan',id:e.pointerId,x:e.clientX,y:e.clientY};startMoving();return}
  forcedTool=(e.buttons&32)?'eraser':(e.pointerType==='pen'&&(e.buttons&2))?'select':null;
  const tool=curTool(),w=toWorld(e.clientX,e.clientY);act={id:e.pointerId,touch:e.pointerType==='touch',tool,x:e.clientX,y:e.clientY,start:w};
  if(doc.guide){const h=guideHandles();for(const k of['move','size','turn'])if(Math.hypot(h[k].x-w.x,h[k].y-w.y)<18/view.z){act.mode='guide';act.kind=k;act.g0=Object.assign({},doc.guide);return}}
  if(sel.size){const h=selHandles(),near=p=>Math.hypot(p.x-w.x,p.y-w.y)<16/view.z;
    if(near(h.turn))return beginTransform('turn',w);const i=h.corners.findIndex(near);if(i>=0)return beginTransform('scale',w,i);
    if(w.x>=h.box.x0&&w.x<=h.box.x1&&w.y>=h.box.y0&&w.y<=h.box.y1)return beginTransform('move',w);
    if(tool!=='pick'){sel.clear();drawOverlay()}}
  if(tool==='select'){act.mode='lasso';act.pts=[w]}
  else if(tool==='pick'){act=null;pickAt(w,true)}
  else if(tool==='pan'){act.mode='pan';startMoving()}
  else if(tool==='eyedrop'){act.mode='eyedrop';eyedrop(e.clientX,e.clientY)}
  else if(tool==='text'){act=null;const l=activeLayer(),old=[...l.items].reverse().find(i=>i.t==='text'&&hitItem(i,w));if(writable())askText(e.clientX,e.clientY,w,old)}
  else if(tool==='bucket'){act=null;bucket(e.clientX,e.clientY)}
  else if(tool==='nudge'){const l=writable();if(!l){act=null;return}act.mode='nudge';act.layer=l;act.r=brushOf('nudge').size/view.z;act.map=new Map();act.items=l.items.slice();act.last=w}
  else if(tool==='line'||tool==='box'||tool==='ellipse'||tool==='dim'){if(!writable()){act=null;return}act.mode='shape';act.a=snap(w);act.b=act.a}
  else if(tool==='fill'){if(!writable()){act=null;return}act.mode='area';act.pts=[w]}
  else{startStroke(e,tool,w);return}
  compose()}
function move(e){hover={x:e.clientX,y:e.clientY,type:e.pointerType};
  if(e.pointerType==='pen'){lastPen=performance.now();report(e)}
  const t=touches.get(e.pointerId);if(t){t.x=e.clientX;t.y=e.clientY;if(gesture){moveGesture();return}}
  if(!act){if(e.pointerType!=='touch')drawOverlay();return}if(e.pointerId!==act.id)return;e.preventDefault();
  const list=(e.getCoalescedEvents&&e.getCoalescedEvents().length)?e.getCoalescedEvents():[e],w=toWorld(e.clientX,e.clientY);
  switch(act.mode){
    case'pan':view.x+=e.clientX-act.x;view.y+=e.clientY-act.y;act.x=e.clientX;act.y=e.clientY;compose();break;
    case'draw':if(Math.hypot(e.clientX-act.x,e.clientY-act.y)>3){act.x=e.clientX;act.y=e.clientY;if(!act.done)arm()}for(const c of list)strokeTo(c);break;
    case'shape':act.b=perspectiveSnap(act.a,snap(w));act.cur={x:e.clientX,y:e.clientY};drawOverlay();break;
    case'lasso':case'area':for(const c of list)act.pts.push(toWorld(c.clientX,c.clientY));drawOverlay();break;
    case'xform':moveTransform(w);break;
    case'eyedrop':eyedrop(e.clientX,e.clientY);break;
    case'guide':{const g=doc.guide;if(act.kind==='move'){g.cx=act.g0.cx+w.x-act.start.x;g.cy=act.g0.cy+w.y-act.start.y}
      else if(act.kind==='size'){const u=guideLocal(w);g.w=Math.max(20,Math.abs(u.x)*2);if(g.type!=='line')g.h=Math.max(20,Math.abs(u.y)*2);else g.rot=Math.atan2(w.y-g.cy,w.x-g.cx);say(fmtLen(g.w)+(g.type==='line'?'':' × '+fmtLen(g.h)))}
      else{let a=Math.atan2(w.y-g.cy,w.x-g.cx)+Math.PI/2;const near=Math.round(a/(Math.PI/12))*Math.PI/12;if(Math.abs(a-near)<.06)a=near;g.rot=a}drawOverlay();break}
    case'nudge':{const dx=w.x-act.last.x,dy=w.y-act.last.y;act.last=w;let changed=false;
      act.layer.items=act.layer.items.map(it=>{if(it.t!=='s'&&it.t!=='fill')return it;const b=boundsOf(it);if(w.x<b.x0-act.r||w.x>b.x1+act.r||w.y<b.y0-act.r||w.y>b.y1+act.r)return it;
        let hit=false;const pts=it.pts.map(p=>{const d=Math.hypot(p.x-w.x,p.y-w.y);if(d>=act.r)return p;hit=true;const f=(1-d/act.r)**2*(3-2*(1-d/act.r))*1;return Object.assign({},p,{x:p.x+dx*f,y:p.y+dy*f})});
        if(!hit)return it;changed=true;const n=Object.assign({},it,{pts});delete n.corners;return n});
      if(changed)redrawLayer(act.layer);act.changed=act.changed||changed;drawOverlay();break}}}
function up(e){if(e.pointerType==='pen')lastPen=performance.now();
  if(touches.delete(e.pointerId)&&gesture){if(!touches.size){const g=gesture;gesture=null;if(!g.moved&&performance.now()-g.t<350){moving=null;compose();if(g.n===2)doUndo();else if(g.n===3)doRedo()}else stopMoving()}return}
  if(!act||e.pointerId!==act.id)return;clearTimeout(holdTimer);const a=act;
  if(e.type==='pointercancel'){cancelAct();return}
  if(a.mode==='draw'){endStroke();act=null}
  else{act=null;
    if(a.mode==='pan')stopMoving();
    else if(a.mode==='shape'){const d=Math.hypot(a.b.x-a.a.x,a.b.y-a.a.y);if(d*view.z>4){const br=brushOf(a.tool),s=shapeOf(a.tool,a.a,a.b);
        if(a.tool==='dim')addItems([{id:nid(),t:'dim',a:{x:a.a.x,y:a.a.y},b:{x:a.b.x,y:a.b.y},c:prefs.colour,op:1}]);
        else{const item={id:nid(),t:'s',b:'fixed',o:{},c:prefs.colour,size:br.size,op:br.op,pts:s.pts,corners:s.corners};addItems(symCopies().map((m,i)=>i?transformItem(item,m):item))}say(s.label)}}
    else if(a.mode==='area'){if(a.pts.length>2){const br=brushOf('fill');addItems([{id:nid(),t:'fill',c:prefs.colour,op:br.op,pts:a.pts}]);say('Area '+areaText(a.pts))}}
    else if(a.mode==='lasso'){const f=a.pts[0];if(a.pts.every(p=>Math.hypot(p.x-f.x,p.y-f.y)*view.z<8))pickAt(f,false);else lasso(a.pts)}
    else if(a.mode==='xform'){const T=a.T;if(T!==M.id)replaceSel(i=>transformItem(i,T));else redrawLayer(selLayer)}
    else if(a.mode==='nudge'){if(a.changed){const after=a.layer.items;a.layer.items=a.items;changeItems([{layer:a.layer,items:after}])}}
    else if(a.mode==='guide')save()}
  forcedTool=null;drawOverlay();compose();save()}
function cancelAct(){clearTimeout(holdTimer);const a=act;act=null;live=null;forcedTool=null;if(!a)return;
  if(a.mode==='nudge')a.layer.items=a.items;if(a.mode==='xform'||a.mode==='nudge')redrawLayer(a.layer||selLayer);if(a.mode==='pan')moving=null;drawOverlay();compose()}

/* two or three fingers: move, zoom, turn; a quick tap undoes or redoes */
function geo(){const p=[...touches.values()],cx=p.reduce((s,q)=>s+q.x,0)/p.length,cy=p.reduce((s,q)=>s+q.y,0)/p.length;return{cx,cy,d:p.length>1?Math.hypot(p[1].x-p[0].x,p[1].y-p[0].y):0,a:p.length>1?Math.atan2(p[1].y-p[0].y,p[1].x-p[0].x):0,count:p.length}}
function startGesture(){const g=geo();gesture=Object.assign(g,{t:gesture?gesture.t:performance.now(),moved:gesture?gesture.moved:false,n:Math.max(g.count,gesture?gesture.n:0),view:Object.assign({},view)})}
function moveGesture(){const g=geo();if(g.count!==gesture.count){startGesture();return}
  if(!gesture.moved&&![...touches.values()].some(q=>Math.hypot(q.x-q.x0,q.y-q.y0)>10))return;gesture.moved=true;startMoving();
  const v0=gesture.view,z=clamp(v0.z*(gesture.d&&g.d?g.d/gesture.d:1),.05,16);let turn=g.a-gesture.a;turn=Math.atan2(Math.sin(turn),Math.cos(turn));
  let r=v0.r+(Math.abs(turn)>.12||v0.r?turn:0);if(Math.abs(Math.atan2(Math.sin(r),Math.cos(r)))<.06)r=0;
  setView(v0,gesture.cx,gesture.cy,g.cx,g.cy,z,r);compose()}
/* keep the point under (fx,fy) under (tx,ty) */
function setView(v0,fx,fy,tx,ty,z,r){const k=z/v0.z,da=r-v0.r,c=Math.cos(da)*k,s=Math.sin(da)*k,dx=v0.x-fx,dy=v0.y-fy;view={x:tx+dx*c-dy*s,y:ty+dx*s+dy*c,z,r};doc.view=view;updateZoom()}
let wheelTimer=0;
function onWheel(e){e.preventDefault();startMoving();const v=view;setView(v,e.clientX,e.clientY,e.clientX,e.clientY,clamp(v.z*Math.exp(-e.deltaY*(e.ctrlKey?.008:.0015)),.05,16),v.r);compose();clearTimeout(wheelTimer);wheelTimer=setTimeout(stopMoving,180)}
function zoomTo(z,r){setView(view,W/2,H/2,W/2,H/2,z,r);moving=null;render();save()}
function fitAll(){const b=unionBounds(allItems());if(!b){view={x:W/2,y:H/2,z:1,r:0}}else{const z=clamp(Math.min((W-120)/(b.x1-b.x0),(H-160)/(b.y1-b.y0)),.05,4);view={x:W/2-(b.x0+b.x1)/2*z,y:H/2-(b.y0+b.y1)/2*z,z,r:0}}doc.view=view;updateZoom();render();save()}

/* ---------- what sits above the picture: guides, handles, previews ---------- */
function drawOverlay(){if(!doc)return;reset(ox);ox.clearRect(0,0,overC.width,overC.height);const base=baseM(),px=1/view.z,blue='#1f8fe0';
  if(doc.sym.mode!=='off'){const c=doc.sym.c||{x:0,y:0},r=visibleWorld(),L=Math.hypot(r.x1-r.x0,r.y1-r.y0)*2;setM(ox,base);ox.strokeStyle='rgba(200,60,160,.6)';ox.lineWidth=px;ox.setLineDash([6*px,6*px]);ox.beginPath();
    const rays=doc.sym.mode==='radial'?Array.from({length:doc.sym.n},(_,i)=>i*TAU/doc.sym.n):doc.sym.mode==='v'?[Math.PI/2,-Math.PI/2]:doc.sym.mode==='h'?[0,Math.PI]:[0,Math.PI/2,Math.PI,-Math.PI/2];
    for(const a of rays){ox.moveTo(c.x,c.y);ox.lineTo(c.x+Math.cos(a)*L,c.y+Math.sin(a)*L)}ox.stroke();ox.setLineDash([])}
  if(doc.guide){const g=doc.guide;setM(ox,base);ox.save();ox.translate(g.cx,g.cy);ox.rotate(g.rot);ox.strokeStyle=blue;ox.fillStyle='rgba(31,143,224,.08)';ox.lineWidth=2*px;ox.beginPath();
    if(g.type==='line'){ox.moveTo(-1e4,0);ox.lineTo(1e4,0)}else if(g.type==='ellipse')ox.ellipse(0,0,g.w/2,g.h/2,0,0,TAU);else ox.rect(-g.w/2,-g.h/2,g.w,g.h);
    if(g.type!=='line')ox.fill();ox.stroke();ox.restore();const h=guideHandles();for(const k in h){ox.beginPath();ox.arc(h[k].x,h[k].y,9*px,0,TAU);ox.fillStyle=k==='move'?blue:'#fff';ox.fill();ox.stroke()}}
  if(act&&act.mode==='shape'){const br=brushOf(act.tool),s=shapeOf(act.tool,act.a,act.b);setM(ox,base);
    if(act.tool==='dim')paintDim(ox,{a:act.a,b:act.b,c:curColour()});
    else{ox.strokeStyle=curColour();ox.lineWidth=br.size;ox.lineCap=ox.lineJoin='round';ox.globalAlpha=br.op;for(const m of symCopies()){ox.beginPath();s.pts.forEach((p,i)=>{const q=M.at(m,p.x,p.y);i?ox.lineTo(q.x,q.y):ox.moveTo(q.x,q.y)});ox.stroke()}ox.globalAlpha=1}
    if(act.b.hit){ox.strokeStyle=blue;ox.lineWidth=2*px;ox.beginPath();ox.arc(act.b.x,act.b.y,7*px,0,TAU);ox.stroke()}
    if(doc.measure&&act.cur&&act.tool!=='dim')label(s.label,act.cur.x+14,act.cur.y-30)}
  if(act&&(act.mode==='lasso'||act.mode==='area')){setM(ox,base);ox.beginPath();act.pts.forEach((p,i)=>i?ox.lineTo(p.x,p.y):ox.moveTo(p.x,p.y));
    if(act.mode==='area'){ox.fillStyle=curColour();ox.globalAlpha=brushOf('fill').op;ox.fill();ox.globalAlpha=1}else{ox.strokeStyle=blue;ox.lineWidth=1.5*px;ox.setLineDash([6*px,4*px]);ox.stroke();ox.setLineDash([])}}
  if(act&&act.mode==='xform'){setM(ox,M.mul(base,M.mul(act.T,M.inv(base))));ox.drawImage(act.ghost,0,0)}
  if(sel.size){const h=selHandles(),T=act&&act.mode==='xform'?act.T:M.id,c=h.corners.map(p=>M.at(T,p.x,p.y)),t=M.at(T,h.turn.x,h.turn.y);setM(ox,base);ox.strokeStyle=blue;ox.lineWidth=1.5*px;ox.fillStyle='#fff';
    ox.beginPath();c.forEach((p,i)=>i?ox.lineTo(p.x,p.y):ox.moveTo(p.x,p.y));ox.closePath();ox.moveTo((c[0].x+c[1].x)/2,(c[0].y+c[1].y)/2);ox.lineTo(t.x,t.y);ox.stroke();
    for(const p of[...c,t]){ox.beginPath();ox.arc(p.x,p.y,7*px,0,TAU);ox.fill();ox.stroke()}}
  /* a ring shows the size under a hovering pen or mouse */
  if(hover&&!act&&hover.type!=='touch'){const t=curTool(),br=brushOf(t);if(!br.tool||t==='nudge'){const r=t==='nudge'?br.size:br.size*view.z/2;reset(ox);ox.setTransform(DPR,0,0,DPR,0,0);ox.strokeStyle='rgba(128,128,128,.8)';ox.lineWidth=1;ox.beginPath();ox.arc(hover.x,hover.y,Math.max(2,r),0,TAU);ox.stroke()}}
  reset(ox);$('selbar').hidden=!sel.size}
function label(text,x,y){ox.setTransform(DPR,0,0,DPR,0,0);ox.font='13px system-ui,sans-serif';const w=ox.measureText(text).width;ox.fillStyle=paper().bg;ox.fillRect(x-6,y,w+12,22);ox.fillStyle=paper().ink;ox.textBaseline='middle';ox.fillText(text,x,y+11)}
