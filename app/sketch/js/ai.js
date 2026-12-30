'use strict';
/* What an AI may ask of this page: the sketch as numbers, new and changed objects, and a picture. Design Studio
   passes the calls on (Host::sketch). Lengths are mm in the sketch's own scale and y goes up, as in its 2D drawing. */
const AI={step:null,timer:0};
const aiMm=()=>{const s=SCALES[doc.scale];return(s.u==='ft'?s.v*304.8:s.v)*doc.ratio/CELL};
const aiNum=v=>Math.round(v*100)/100+0;
const aiOut=p=>[aiNum(p.x*aiMm()),aiNum(-p.y*aiMm())];
const aiFail=t=>{throw new Error(t)};
function aiIn(p,what='A point'){if(!Array.isArray(p)||p.length<2||!p.slice(0,2).every(Number.isFinite))aiFail(what+' is [x,y] in mm');return{x:p[0]/aiMm(),y:-p[1]/aiMm()}}
const aiLen=(v,what)=>{if(!Number.isFinite(v)||v<=0)aiFail(what+' must be a number above 0, in mm');return v/aiMm()};
const aiEraser=it=>it.t==='s'&&BRUSHES[it.b]&&BRUSHES[it.b].erase;
const aiLayer=name=>doc.layers.find(l=>l.name.toLowerCase()===String(name).toLowerCase());
function aiWhere(name){const l=name==null?activeLayer():aiLayer(name);
  if(!l){const n={id:nid(),name:String(name).slice(0,60),on:true,lock:false,op:1,blend:'source-over',items:[]};doc.layers.push(n);return n}
  if(l.lock)aiFail('The layer "'+l.name+'" is locked. sketch.layer("'+l.name+'",{locked:false}) unlocks it');return l}

/* ---------- one script, one undo ---------- */
const aiState=()=>({id:doc.id,order:doc.layers.slice(),props:doc.layers.map(l=>Object.assign({},l)),active:doc.active,name:doc.name,scale:doc.scale,ratio:doc.ratio,paper:doc.paper,grid:Object.assign({},doc.grid)});
function aiPut(s){s.order.forEach((l,i)=>Object.assign(l,s.props[i]));doc.layers=s.order.slice();doc.active=s.active;doc.name=s.name;doc.scale=s.scale;doc.ratio=s.ratio;doc.paper=s.paper;doc.grid=Object.assign({},s.grid);$('title').value=doc.name}
function aiShow(){if(sel.size)sel.clear();render();refreshPanels();buildAll();drawOverlay()}
/* the pen waits while a script is at work, so that its strokes are never part of what is taken back */
function aiHold(on){document.body.style.pointerEvents=on?'none':'';clearTimeout(AI.timer);if(on)AI.timer=setTimeout(()=>aiEnd(false),60000)}
async function aiBegin(){if(AI.step)return;
  for(let i=0;act&&i<100;i++)await new Promise(r=>setTimeout(r,100));
  if(act)aiFail('The person is drawing. Try again when the pen is up');
  AI.step={before:aiState(),undo:undoStack,redo:redoStack,changed:false,made:null,from:null};undoStack=[];redoStack=[];aiHold(true)}
async function aiEnd(keep,key){const s=AI.step;if(!s)return{};AI.step=null;aiHold(false);
  if(keep){undoStack=s.undo;redoStack=s.changed?[]:s.redo;
    if(s.changed){const a=s.before,b=aiState();undoStack.push({u:()=>aiPut(a),r:()=>aiPut(b),ai:key});if(undoStack.length>150)undoStack.shift();aiShow();save()}
    return{changed:s.changed}}
  if(s.from){const gone=s.made;await tx('docs','readonly',o=>o.get(s.from)).then(d=>d&&openDoc(d));if(gone)await tx('docs','readwrite',o=>o.delete(gone));return{}}
  undoStack=s.undo;redoStack=s.redo;if(s.changed)aiPut(s.before),aiShow();return{}}
const aiTouch=()=>{AI.step.changed=true;aiHold(true)};

/* ---------- reading ---------- */
const aiClosed=it=>{const a=it.pts[0],b=it.pts[it.pts.length-1];return it.pts.length>3&&Math.hypot(a.x-b.x,a.y-b.y)<Math.max(1,it.size*.6)};
/* what a line made with a shape tool is, from its corners */
function aiShape(pts,corners,closed){const c=corners,near=q=>pts.some(p=>Math.hypot(p.x-q.x,p.y-q.y)<1.5);
  if(c&&c.length===1){ /* the points lie on it: x²A + y²B = 1 about its middle gives the true radii, which their box does not */
    let xx=0,xy=0,yy=0,x1=0,y1=0;const at=pts.map(p=>[(p.x-c[0].x)**2,(p.y-c[0].y)**2]);for(const[x,y]of at){xx+=x*x;xy+=x*y;yy+=y*y;x1+=x;y1+=y}
    const d=xx*yy-xy*xy,A=(x1*yy-y1*xy)/d,B=(y1*xx-x1*xy)/d;if(!(A>0&&B>0)||at.some(([x,y])=>Math.abs(x*A+y*B-1)>.02))return null; /* turned since: its points say more */
    const rx=1/Math.sqrt(A),ry=1/Math.sqrt(B);return Math.abs(rx-ry)<(rx+ry)*.005?{type:'circle',center:aiOut(c[0]),radius:aiNum((rx+ry)/2*aiMm())}:{type:'ellipse',center:aiOut(c[0]),rx:aiNum(rx*aiMm()),ry:aiNum(ry*aiMm())}}
  if(c&&c.length===3&&!closed&&!near(c[2]))return{type:'arc',center:aiOut(c[2]),radius:aiNum(Math.hypot(c[0].x-c[2].x,c[0].y-c[2].y)*aiMm()),points:[pts[0],pts[pts.length>>1],pts[pts.length-1]].map(aiOut)};
  if(c&&c.length===2)return{type:'line',points:c.map(aiOut)};
  if(c&&c.length>2)return{type:'polyline',points:c.map(aiOut),closed};
  return null}
function aiSay(it,layer,tidy){const o={id:'s'+it.id,layer:layer.name};let shape;
  if(it.t==='s'){const closed=aiClosed(it);shape=aiShape(it.pts,it.corners,closed);
    if(!shape&&tidy&&it.pts.length>5){const r=recognise(it.pts);if(r)shape=Object.assign(aiShape(r.pts,r.corners,aiClosed({pts:r.pts,size:it.size})),{tidied:true})}
    if(!shape){let eps=1.2,a=rdp(it.pts,eps);while(a.length>300)a=rdp(it.pts,eps*=1.7);shape={type:'freehand',points:a.map(aiOut),closed}}
    Object.assign(o,shape);o.brush=it.b;o.width=aiNum(it.size)}
  else if(it.t==='fill')Object.assign(o,{type:'fill',points:rdp(it.pts,.8).map(aiOut)});
  else if(it.t==='text'){const z=M.scaleOf(it.m);Object.assign(o,{type:'text',text:it.text,at:aiOut(M.at(it.m,0,it.size*.85)),height:aiNum(it.size*.7*z*aiMm()),angle:aiNum(-Math.atan2(it.m[1],it.m[0])*180/Math.PI)})}
  else if(it.t==='dim')Object.assign(o,{type:'dimension',points:[aiOut(it.a),aiOut(it.b)],length:aiNum(Math.hypot(it.b.x-it.a.x,it.b.y-it.a.y)*aiMm())});
  else{const b=boundsOf(it);Object.assign(o,{type:'picture',box:aiBox(b)})}
  if(it.c)o.color=it.c;if(it.op!=null&&it.op<1)o.opacity=aiNum(it.op);return o}
const aiBox=b=>{const k=aiMm();return[[aiNum(b.x0*k),aiNum(-b.y1*k)],[aiNum(b.x1*k),aiNum(-b.y0*k)]]};
const aiSharp=it=>{ /* the bounds without the room kept for a brush */
  if(it.t!=='s')return boundsOf(it);let x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;for(const p of it.pts){x0=Math.min(x0,p.x);y0=Math.min(y0,p.y);x1=Math.max(x1,p.x);y1=Math.max(y1,p.y)}return{x0,y0,x1,y1}};
function aiUnion(list){let b=null;for(const it of list){const q=aiSharp(it);b=b?{x0:Math.min(b.x0,q.x0),y0:Math.min(b.y0,q.y0),x1:Math.max(b.x1,q.x1),y1:Math.max(b.y1,q.y1)}:Object.assign({},q)}return b}
function aiPick(q){const out=[];const want=q.layer==null?null:aiLayer(q.layer)||aiFail('There is no sketch layer called "'+q.layer+'". There are: '+doc.layers.map(l=>l.name).join(', '));
  let box=null;if(q.in){const a=aiIn(q.in[0],'A corner'),b=aiIn(q.in[1],'A corner');box={x0:Math.min(a.x,b.x),y0:Math.min(a.y,b.y),x1:Math.max(a.x,b.x),y1:Math.max(a.y,b.y)}}
  for(const l of doc.layers){if(want?l!==want:!l.on&&!q.hidden)continue;
    for(const it of l.items){if(aiEraser(it)||(q.selected&&!sel.has(it)))continue;
      if(box){const b=aiSharp(it);if(b.x0<box.x0||b.y0<box.y0||b.x1>box.x1||b.y1>box.y1)continue}
      const o=aiSay(it,l,q.tidy===true);if(!q.type||o.type===q.type)out.push(o)}}
  return out}
function aiFind(ids){const want=new Set([].concat(ids).map(i=>{const s=i&&typeof i==='object'?i.id:i;return parseInt(String(s).replace(/^s/,''),10)})),hit=[];
  for(const l of doc.layers)for(const it of l.items)if(want.has(it.id))hit.push([l,it]);
  if(!hit.length||new Set(hit.map(h=>h[1].id)).size<want.size)aiFail('An object is not in this sketch any more; sketch.objects() gives those there are');
  for(const[l]of hit)if(l.lock)aiFail('The layer "'+l.name+'" is locked. sketch.layer("'+l.name+'",{locked:false}) unlocks it');
  return hit}

/* ---------- making and changing ---------- */
const aiColour=c=>{if(c==null)return null;if(!/^#[0-9a-f]{6}$/i.test(c))aiFail('A color is "#rrggbb"');return c.toLowerCase()};
function aiMake(o){if(!o||typeof o!=='object')aiFail('sketch.add() takes objects like {type:"line",from:[0,0],to:[1000,0]}');
  const brush=o.brush||'fixed',stroke=(pts,corners)=>{if(!BRUSHES[brush]||BRUSHES[brush].slice||BRUSHES[brush].erase)aiFail('There is no brush "'+brush+'". There are: '+Object.keys(BRUSHES).filter(b=>!BRUSHES[b].erase&&!BRUSHES[b].slice).join(', '));
      const it={t:'s',b:brush,o:{},c:aiColour(o.color),size:Number.isFinite(o.width)?clamp(o.width,.3,200):brush==='fixed'?2.5:brushOf(brush).size,op:Number.isFinite(o.opacity)?clamp(o.opacity,.02,1):1,pts};if(corners)it.corners=corners;return it},
    shape=(kind,a,b)=>{const s=shapeOf(kind,a,b);return stroke(s.pts,s.corners)};
  switch(o.type){
    case'line':return shape('line',aiIn(o.from,'from'),aiIn(o.to,'to'));
    case'rect':{const a=aiIn(o.at||o.from,'at'),b=o.to?aiIn(o.to,'to'):{x:a.x+aiLen(o.width_mm??o.w,'w'),y:a.y-aiLen(o.height_mm??o.h,'h')};return shape('box',a,b)}
    case'polyline':case'freehand':{if(!Array.isArray(o.points)||o.points.length<2)aiFail('points is a list of [x,y] in mm');let c=o.points.map(p=>aiIn(p));
      if(o.type==='freehand'){const pts=[];for(let i=0;i<c.length;i++){const p=[c[i-1]||c[i],c[i],c[i+1]||c[i],c[i+2]||c[i+1]||c[i]];if(i===c.length-1){pts.push({x:c[i].x,y:c[i].y,p:.5,t:0});break}
          const n=Math.max(1,Math.ceil(Math.hypot(p[2].x-p[1].x,p[2].y-p[1].y)/4));for(let j=0;j<n;j++){const t=j/n,f=k=>.5*(2*p[1][k]+(p[2][k]-p[0][k])*t+(2*p[0][k]-5*p[1][k]+4*p[2][k]-p[3][k])*t*t+(3*p[1][k]-p[0][k]-3*p[2][k]+p[3][k])*t*t*t);pts.push({x:f('x'),y:f('y'),p:.5,t:0})}}return stroke(pts)}
      return stroke(poly(o.closed?[...c,c[0]]:c),c)}
    case'circle':case'ellipse':{const c=aiIn(o.center,'center'),rx=aiLen(o.type==='circle'?o.radius:o.rx,'radius'),ry=o.type==='circle'?rx:aiLen(o.ry,'ry');return shape('ellipse',{x:c.x-rx,y:c.y-ry},{x:c.x+rx,y:c.y+ry})}
    case'arc':{const c=aiIn(o.center,'center'),r=aiLen(o.radius,'radius'),a0=-(o.start||0)*Math.PI/180;let a1=-(o.end||0)*Math.PI/180;while(a1>=a0)a1-=TAU;const pts=ellipsePts(c.x,c.y,r,r,a0,a1);return stroke(pts,[pts[0],pts[pts.length-1],c])}
    case'fill':{if(!Array.isArray(o.points)||o.points.length<3)aiFail('points is a list of at least three [x,y] in mm');return{t:'fill',c:aiColour(o.color),op:Number.isFinite(o.opacity)?clamp(o.opacity,.02,1):.35,pts:o.points.map(p=>aiIn(p))}}
    case'text':{if(typeof o.text!=='string'||!o.text)aiFail('text is missing');const p=aiIn(o.at,'at'),size=o.height?aiLen(o.height,'height')/.7:brushOf('text').size*2.4,turn=-(o.angle||0)*Math.PI/180;
      return{t:'text',text:o.text.slice(0,4000),size,c:aiColour(o.color),op:1,m:M.mul(M.mul(M.move(p.x,p.y),M.about(0,0,1,1,turn)),M.move(0,-size*.85))}}
    case'dimension':return{t:'dim',a:aiIn(o.from,'from'),b:aiIn(o.to,'to'),c:aiColour(o.color),op:1};
    default:aiFail('type is line, rect, polyline, freehand, circle, ellipse, arc, text, dimension or fill, not "'+o.type+'"')}}
const aiDocs=async()=>(await tx('docs','readonly',s=>s.getAll()))||[];
/* another sketch: only as the first thing a script does, so that taking back stays whole */
async function aiTurnTo(d,made){if(AI.step.changed)aiFail('Going to another sketch has to come before any change');const from=doc.id;await saveNow(true);openDoc(d);if(made)await saveNow(true);
  AI.step=Object.assign(AI.step,{before:aiState(),undo:[],redo:[],from:AI.step.from||from,made:made?d.id:AI.step.made});undoStack=[];redoStack=[]}

const aiOps={
  async info(){const all=allItems().filter(i=>!aiEraser(i)),b=aiUnion(all),wiped=doc.layers.reduce((n,l)=>n+l.items.filter(aiEraser).length,0),docs=await aiDocs();
    const r={name:doc.name,scale:SCALES[doc.scale].l+(doc.ratio!==1?' x '+doc.ratio:'')+' a square',paper:paper().n,layers:{}};
    for(const l of doc.layers)r.layers[l.name]=l.items.filter(i=>!aiEraser(i)).length+(l.on?'':' off')+(l.lock?' locked':'')+(l===activeLayer()?' current':'');
    if(b)r.box=aiBox(b);if(sel.size)r.selected=[...sel].map(i=>'s'+i.id);if(wiped)r.eraser_strokes=wiped;
    const names=docs.sort((x,y)=>(y.when||0)-(x.when||0)).map(d=>d.name);if(!docs.some(d=>d.id===doc.id))names.unshift(doc.name);if(names.length>1)r.sketches=names.slice(0,40);return r},
  objects(a){return aiPick(a||{})},
  add(a){const made=[];for(const o of[].concat(a.list)){const layer=aiWhere(o.layer),it=aiMake(o);it.id=nid();layer.items=layer.items.concat([it]);made.push('s'+it.id)}aiTouch();return made},
  change(a){const hit=aiFind(a.ids),w=a.what||{},k=aiMm(),known=['color','width','opacity','text','layer','move','turn','scale','about'];for(const n of Object.keys(w))if(!known.includes(n))aiFail('sketch.change() takes '+known.join(', ')+', not '+n);
    let T=M.id;const b=aiUnion(hit.map(h=>h[1])),c=w.about?aiIn(w.about,'about'):{x:(b.x0+b.x1)/2,y:(b.y0+b.y1)/2};
    if(w.scale!=null||w.turn!=null)T=M.about(c.x,c.y,w.scale==null?1:w.scale,w.scale==null?1:w.scale,-(w.turn||0)*Math.PI/180);
    if(w.move){const m=aiIn(w.move,'move');T=M.mul(M.move(m.x,m.y),T)}
    const now=new Map();for(const[,it]of hit){const n=T===M.id?Object.assign({},it):transformItem(it,T);n.id=it.id;
      if('color'in w)n.c=aiColour(w.color);if(w.width!=null&&n.t==='s')n.size=clamp(+w.width||1,.3,200);if(w.opacity!=null)n.op=clamp(+w.opacity||0,.02,1);
      if(w.text!=null){if(n.t!=='text')aiFail('Only a text has text');n.text=String(w.text)}now.set(it,n)}
    if(w.layer!=null){const to=aiWhere(w.layer);for(const l of doc.layers)l.items=l.items.filter(i=>!now.has(i));to.items=to.items.concat([...now.values()])}
    else for(const l of doc.layers)if(l.items.some(i=>now.has(i)))l.items=l.items.map(i=>now.get(i)||i);
    aiTouch();return hit.length},
  erase(a){const gone=new Set(aiFind(a.ids).map(h=>h[1]));for(const l of doc.layers)if(l.items.some(i=>gone.has(i)))l.items=l.items.filter(i=>!gone.has(i));aiTouch();return gone.size},
  layer(a){const w=a.what||{},had=aiLayer(a.name),l=had||{id:nid(),name:String(a.name).slice(0,60),on:true,lock:false,op:1,blend:'source-over',items:[]};if(!had)doc.layers.push(l);
    for(const[k,v]of Object.entries(w)){if(k==='on')l.on=!!v;else if(k==='locked')l.lock=!!v;else if(k==='opacity')l.op=clamp(+v||0,0,1);else if(k==='current'){if(v)doc.active=l.id}else if(k==='name')l.name=String(v).slice(0,60)
      else if(k==='remove'){if(v){if(l.lock)aiFail('The layer is locked');if(doc.layers.length<2)aiFail('A sketch keeps one layer');doc.layers=doc.layers.filter(x=>x!==l);if(!layerById(doc.active))doc.active=doc.layers[doc.layers.length-1].id}}
      else aiFail('A sketch layer takes on, locked, opacity, current, name and remove, not '+k)}
    aiTouch();return l.name},
  setup(a){if(a.scale!=null){const i=SCALES.findIndex(s=>s.l===a.scale);if(i<0)aiFail('scale is what one square stands for: '+SCALES.map(s=>s.l).join(', '));doc.scale=i;doc.ratio=1}
    if(a.paper!=null){const i=PAPERS.findIndex(p=>p.n.toLowerCase()===String(a.paper).toLowerCase());if(i<0)aiFail('paper is '+PAPERS.map(p=>p.n).join(', '));doc.paper=i}
    if(a.name!=null){doc.name=String(a.name).slice(0,120)||doc.name;$('title').value=doc.name}aiTouch();return aiOps.info()},
  async new(a){const d=newDoc(a.name||'Untitled sketch');d.scale=doc.scale;d.ratio=doc.ratio;await aiTurnTo(d,true);return d.name},
  async open(a){const all=await aiDocs(),n=String(a.name||'').toLowerCase(),hit=all.filter(d=>d.name.toLowerCase()===n);if(!hit.length)aiFail('There is no sketch called "'+a.name+'". There are: '+all.map(d=>d.name).join(', '));
    const d=hit.sort((x,y)=>(y.when||0)-(x.when||0))[0];if(d.id!==doc.id)await aiTurnTo(d,false);return d.name},
  /* a picture locked underneath, to draw over */
  async under(a){const img=new Image();await new Promise((res,rej)=>{img.onload=res;img.onerror=()=>rej(new Error('The picture could not be read'));img.src=a.png}); /* not decode(): that waits for the page to be on the screen */
    const c=mk(img.naturalWidth,img.naturalHeight);c.getContext('2d').drawImage(img,0,0);
    const src=placeImage(c,null,'image'),k=aiMm();let w=c.width,h=c.height,x=-w/2,y=-h/2;
    if(a.box){const p=aiIn(a.box[0]),q=aiIn(a.box[1]);x=Math.min(p.x,q.x);y=Math.min(p.y,q.y);w=Math.abs(q.x-p.x);h=Math.abs(q.y-p.y)}
    const l={id:nid(),name:String(a.name||'View').slice(0,60),on:true,lock:true,op:1,blend:'source-over',items:[{id:nid(),t:'img',src,w:c.width,h:c.height,m:[w/c.width,0,0,h/c.height,x,y],op:1}]};
    doc.layers.unshift(l);if(activeLayer().lock)doc.active=doc.layers.find(z=>!z.lock)?.id??doc.active;aiTouch();return l.name},
  async picture(a){let b=null;if(a.window){const p=aiIn(a.window[0],'A corner'),q=aiIn(a.window[1],'A corner');b={x0:Math.min(p.x,q.x),y0:Math.min(p.y,q.y),x1:Math.max(p.x,q.x),y1:Math.max(p.y,q.y)}}
    else{b=unionBounds(allItems());if(!b)aiFail('The sketch is empty');const m=Math.max(b.x1-b.x0,b.y1-b.y0)*.03+10;b={x0:b.x0-m,y0:b.y0-m,x1:b.x1+m,y1:b.y1+m}}
    await assetsReady();const w=Math.max(1,b.x1-b.x0),h=Math.max(1,b.y1-b.y0),k=Math.min((a.width||800)/w,(a.height||a.width||800)/h,16);return{png:renderArea(b,k,{bg:true}).toDataURL('image/png'),box:aiBox(b)}},
  /* the newest step, when it is this AI's own */
  undo(a){const e=undoStack[undoStack.length-1];if(!e||!e.ai||(a.key&&e.ai!==a.key))aiFail('The last change of the sketch was not yours, so it is the person\'s to undo');doUndo();return true},
  commit:a=>aiEnd(true,a.key),
  rollback:()=>aiEnd(false)};
const aiLooks=new Set(['info','objects','picture','undo','commit','rollback']);
async function aiCall(op,args){if(!doc)aiFail('The sketch is not ready yet');const f=Object.prototype.hasOwnProperty.call(aiOps,op)&&aiOps[op];if(!f)aiFail('There is no sketch.'+op+'()');
  if(!aiLooks.has(op))await aiBegin();return await f(args||{})}
/* calls are answered one after the other, in the order they came */
let aiQueue=Promise.resolve();
const aiSoon=p=>{let t;return Promise.race([p,new Promise((_,rej)=>{t=setTimeout(()=>rej(new Error('The page took too long')),20000)})]).finally(()=>clearTimeout(t))}; /* one that hangs must not hold up the rest */
function aiAsked(m,reply){aiQueue=aiQueue.then(async()=>{let r;try{r={ok:true,result:await aiSoon(aiCall(m.op,m.args))}}catch(e){r={ok:false,error:String(e&&e.message||e)}}
  if(r.result===undefined)r.result=null;reply(JSON.stringify(Object.assign({type:'ai',id:m.id},r)))})}
