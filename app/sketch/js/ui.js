'use strict';
/* panels, the tool wheel and the bars */
const icon=(n,s=22)=>`<svg viewBox="0 0 24 24" width="${s}" height="${s}" aria-hidden="true"><path d="${ICONS[n]}" fill="none" stroke="currentColor" stroke-width="${n==='grip'?2.6:1.6}" stroke-linecap="round" stroke-linejoin="round"/></svg>`;
const calm=()=>matchMedia('(prefers-reduced-motion:reduce)').matches;
const h=(tag,attrs,...kids)=>{const n=document.createElement(tag);for(const k in attrs||{}){const v=attrs[k];if(k==='on')for(const e in v)n.addEventListener(e,v[e]);else if(k==='html')n.innerHTML=v;else if(v!==false&&v!=null)n.setAttribute(k,v===true?'':v)}for(const c of kids.flat())if(c!=null&&c!==false)n.append(c);return n};
const button=(label,fn,attrs={})=>h('button',Object.assign({type:'button',on:{click:fn}},attrs),label);
const iconButton=(name,title,fn,cls='')=>h('button',{type:'button',class:'ib '+cls,'data-tip':title,'aria-label':title,html:icon(name),on:{click:fn}});
const sep=()=>h('i',{class:'sep','aria-hidden':'true'});
/* a few options sit on one track with a sliding thumb; many become tiles */
const chips=(options,current,fn)=>h('div',{class:options.length<=4?'segc':'chips'},options.map(([v,l])=>button(l,()=>fn(v),{class:v===current?'on':''})));
const toggle=(label,on,fn)=>h('button',{type:'button',class:'switch',role:'switch','aria-checked':String(!!on),on:{click:fn}},h('span',{},label),h('i'));
const fill=(input)=>input.style.setProperty('--p',((input.value-input.min)/(input.max-input.min)*100)+'%');
function slider(name,min,max,value,step,fmt,fn){const out=h('output',{},fmt(value)),input=h('input',{type:'range',min,max,step,value,id:'r-'+name.replace(/\W+/g,'-'),'aria-label':name,on:{input:e=>{const v=+e.target.value;out.textContent=fmt(v);fill(e.target);fn(v)}}});input.value=value;fill(input);return h('label',{class:'slider'},h('span',{},name),out,input)}
/* the marker behind the chosen tool or option slides to it */
const markerAt={};
function thumb(host,key){host.querySelector(':scope > .thumb')?.remove();const on=host.querySelector(':scope > .on'),was=markerAt[key];if(!on){delete markerAt[key];return}
  const x=on.offsetLeft,y=on.offsetTop,t=h('i',{class:'thumb',style:`left:${x}px;top:${y}px;width:${on.offsetWidth}px;height:${on.offsetHeight}px`});
  host.prepend(t);markerAt[key]={x,y};
  if(was&&(was.x!==x||was.y!==y)&&!calm())t.animate([{transform:`translate(${was.x-x}px,${was.y-y}px)`},{transform:'none'}],{duration:240,easing:'cubic-bezier(.2,.8,.2,1)'})}
const pct=v=>Math.round(v*100)+'%';
function setBrush(id,key,value){(prefs.brush[id]=prefs.brush[id]||{})[key]=value;save()}

/* ---------- colour ---------- */
function setColour(c){prefs.colour=c;if(c)prefs.recent=[c,...prefs.recent.filter(x=>x!==c)].slice(0,12);buildWheel();if(sel.size&&c)selAction('colour');save()}
function hsl(h0,s,l){const a=s*Math.min(l,1-l),f=n=>{const k=(n+h0/30)%12;return Math.round(255*(l-a*Math.max(-1,Math.min(k-3,9-k,1)))).toString(16).padStart(2,'0')};return'#'+f(0)+f(8)+f(4)}
function hsv(h0,s,v){const f=n=>{const k=(n+h0/60)%6;return Math.round(255*(v-v*s*Math.max(0,Math.min(k,4-k,1)))).toString(16).padStart(2,'0')};return'#'+f(5)+f(3)+f(1)}
function toHsv(hex){const[r,g,b]=[1,3,5].map(i=>parseInt(hex.slice(i,i+2),16)/255),v=Math.max(r,g,b),d=v-Math.min(r,g,b);let x=0;if(d)x=v===r?((g-b)/d)%6:v===g?(b-r)/d+2:(r-g)/d+4;return[(x*60+360)%360,v?d/v:0,v]}
const NS='http://www.w3.org/2000/svg';
function sv(parent,tag,attrs,text){const n=document.createElementNS(NS,tag);for(const k in attrs)n.setAttribute(k,attrs[k]);if(text!=null)n.textContent=text;parent.appendChild(n);return n}
function arcPath(c,r0,r1,a0,a1){const p=(r,a)=>[c+r*Math.cos(a),c+r*Math.sin(a)],big=a1-a0>Math.PI?1:0;return`M${p(r1,a0)} A${r1} ${r1} 0 ${big} 1 ${p(r1,a1)} L${p(r0,a1)} A${r0} ${r0} 0 ${big} 0 ${p(r0,a0)} Z`}
/* ---------- popover and drawer ---------- */
let popBuild=null,drawerName=null;
function openPopover(build,x,y){const p=$('pop');popBuild={build,x,y};p.textContent='';build(p);p.hidden=false;const w=p.offsetWidth,hh=p.offsetHeight;p.style.left=clamp(x,8,Math.max(8,W-w-8))+'px';p.style.top=clamp(y,8,Math.max(8,H-hh-8))+'px';p.querySelectorAll('.segc').forEach((s,i)=>thumb(s,'pop'+i))}
function refreshPopover(){if(popBuild&&!$('pop').hidden)openPopover(popBuild.build,popBuild.x,popBuild.y)}
function closePopover(){$('pop').hidden=true;popBuild=null}
function markOpen(){document.body.classList.toggle('drawer-open',!!drawerName);document.querySelectorAll('[data-open]').forEach(b=>b.classList.toggle('on',b.dataset.open===drawerName))}
function openDrawer(name){if(drawerName===name){closeDrawer();return}drawerName=name;closeColour();$('drawer').hidden=false;$('hint').hidden=true;markOpen();fillDrawer(true)}
function closeDrawer(){drawerName=null;$('drawer').hidden=true;focusLayer=null;markOpen();compose()}
function refreshPanels(){if(drawerName)fillDrawer();updateZoom()}
/* some of these live in files that load later, so look them up when asked */
const DRAWERS={brushes:['Brushes',d=>brushPanel(d)],layers:['Layers',d=>layerPanel(d)],precision:['Precision',d=>precisionPanel(d)],canvas:['Canvas and pen',d=>canvasPanel(d)],library:['Objects',d=>libraryPanel(d)],imports:['Import',d=>importPanel(d)],exports:['Export',d=>exportPanel(d)]};
function fillDrawer(fresh){const[title,build]=DRAWERS[drawerName],d=$('drawer'),top=fresh?0:d.scrollTop;d.textContent='';const body=h('div',{class:'body'+(fresh?' swap':'')});d.append(h('div',{class:'head'},h('h2',{},title),iconButton('close','Close',closeDrawer)),body);build(body);d.scrollTop=top;body.querySelectorAll('.segc').forEach((s,i)=>thumb(s,drawerName+i))}

/* ---------- brushes ---------- */
/* brush shapes in the panels use the interface's ink, so they show in dark mode too */
const uiInk=()=>getComputedStyle(document.documentElement).getPropertyValue('--ink').trim()||'#17202a';
function preview(id,w=150,hh=36){const c=mk(w*2,hh*2);const g=c.getContext('2d'),br=brushOf(id),size=Math.min(br.size,hh*.45),item={id:7,t:'s',b:id,o:{},c:br.erase?'#888888':uiInk(),size,op:br.op,pts:[]},pad=size/2+4;
  for(let i=0;i<=60;i++){const t=i/60;item.pts.push({x:pad+t*(w-pad*2),y:hh/2+Math.sin(t*TAU)*hh*.16,p:.15+.8*Math.sin(t*Math.PI),t:0,v:.5})}
  const whole=Object.assign({},item,{op:Math.max(.55,br.op),o:{erase:false,flow:Math.max(.3,br.flow),screen:false,blend:'source-over'}});paintItem(g,whole,[2,0,0,2,0,0],mk(w*2,hh*2));return c}
function chooseBrush(id){prefs.tool=null;prefs.slots[prefs.slot]=id;sel.clear();drawOverlay();buildAll();fillDrawer();save()}
function brushPanel(d){const id=slotTool(),b=brushOf(id);
  if(!BRUSHES[id].tool){const box=h('details',{class:'settings',open:prefs.openSettings},h('summary',{html:'<span>More settings</span>'+icon('chevron',18)}));box.addEventListener('toggle',()=>{prefs.openSettings=box.open});
    const s=(label,key,min,max,step,fmt,into=box)=>into.append(slider(label,min,max,b[key],step,fmt,v=>{setBrush(id,key,v);buildWheel()}));
    d.append(h('h3',{},BRUSHES[id].name));s('Size','size',1,200,.5,v=>Math.round(v*10)/10,d);s('Opacity','op',.05,1,.01,pct,d);s('Smoothing','sm',0,100,1,v=>v+'%',d);
    if(!b.slice){s('Pressure to size','pSize',0,2,.05,pct);
      if(!b.vector){s('Pressure to flow','pFlow',0,1.5,.05,pct);s('Tilt to size','tSize',0,4,.1,pct);s('Tilt to flow','tFlow',0,1,.05,pct);s('Flow','flow',.02,1,.01,pct);s('Spacing','space',.02,2.5,.01,pct);s('Scatter','scatter',0,6,.1,v=>v.toFixed(1));s('Size jitter','jSize',0,1,.05,pct)}
      else s('Taper','taper',0,120,1,v=>v)}
    box.append(button('Reset this brush',()=>{delete prefs.brush[id];buildWheel();fillDrawer();save()}));d.append(box)}
  d.append(h('p',{class:'small'},'A tap puts the brush in the highlighted slot of the wheel.'));
  for(const cat of['Pens','Pencils','Markers','Paint','Effects','Erasers']){d.append(h('h3',{},cat));
    for(const br of Object.values(BRUSHES).filter(x=>x.cat===cat)){const row=button('',()=>chooseBrush(br.id),{class:'brush'+(br.id===id?' on':''),'data-brush':br.id});row.append(h('span',{},br.name),preview(br.id));d.append(row)}}
  d.querySelector('h3')?.classList.add('first')}

/* ---------- layers ---------- */
const BLENDS=[['source-over','Normal'],['multiply','Multiply'],['screen','Screen'],['overlay','Overlay'],['darken','Darken'],['lighten','Lighten'],['color-dodge','Colour dodge'],['color-burn','Colour burn'],['hard-light','Hard light'],['soft-light','Soft light'],['difference','Difference'],['exclusion','Exclusion'],['lighter','Add'],['hue','Hue'],['saturation','Saturation'],['color','Colour'],['luminosity','Luminosity']];
function layerThumb(l){const c=mk(112,80),b=unionBounds(allItems());if(!b||!l.items.length)return c;const k=Math.min(112/(b.x1-b.x0),80/(b.y1-b.y0)),g=c.getContext('2d'),buf=mk(112,80),base=[k,0,0,k,-b.x0*k,-b.y0*k];for(const it of l.items)paintItem(g,it,base,buf);return c}
function newLayer(){const l={id:nid(),name:'Layer '+(doc.layers.length+1),on:true,lock:false,op:1,blend:'source-over',items:[]};changeLayers(()=>{doc.layers.splice(doc.layers.indexOf(activeLayer())+1,0,l);doc.active=l.id});sel.clear();render();refreshPanels()}
function layerDo(fn){changeLayers(fn);sel.clear();render();refreshPanels()}
function mergeDown(){const l=activeLayer(),i=doc.layers.indexOf(l);if(i<1)return;const under=doc.layers[i-1];if(l.lock||under.lock){say('Unlock both layers to merge them');return}
  const moved=l.items.map(it=>l.op<1?Object.assign({},it,{id:it.id,op:(it.op==null?1:it.op)*l.op}):it);
  layerDo(()=>{under.items=under.items.concat(moved);doc.layers.splice(i,1);doc.active=under.id})}
function layerPanel(d){const act0=activeLayer();d.append(h('div',{class:'actions'},iconButton('newlayer','New layer',newLayer),
    iconButton('copy','Duplicate layer',()=>layerDo(()=>{const l=activeLayer(),c=Object.assign({},l,{id:nid(),name:l.name+' copy',items:l.items.slice()});doc.layers.splice(doc.layers.indexOf(l)+1,0,c);doc.active=c.id})),
    iconButton('up','Move layer up',()=>{const i=doc.layers.indexOf(activeLayer());if(i<doc.layers.length-1)layerDo(()=>{const[l]=doc.layers.splice(i,1);doc.layers.splice(i+1,0,l)})}),
    iconButton('down','Move layer down',()=>{const i=doc.layers.indexOf(activeLayer());if(i>0)layerDo(()=>{const[l]=doc.layers.splice(i,1);doc.layers.splice(i-1,0,l)})}),
    iconButton('merge','Merge with the layer below',mergeDown),
    iconButton('focus','Dim the other layers',()=>{focusLayer=focusLayer?null:doc.active;compose()}),
    iconButton('trash','Delete layer',()=>{if(doc.layers.length<2){say('A drawing needs one layer');return}layerDo(()=>{const i=doc.layers.indexOf(activeLayer());doc.layers.splice(i,1);doc.active=doc.layers[Math.max(0,i-1)].id})},'danger')));
  d.append(h('div',{class:'active-layer'},slider('Layer opacity',0,1,act0.op,.01,pct,v=>{act0.op=v;compose();save()}),
    h('label',{class:'field'},h('span',{},'Blend'),h('select',{id:'blend',on:{change:e=>{act0.blend=e.target.value;compose();save()}}},BLENDS.map(([v,n])=>h('option',{value:v,selected:act0.blend===v},n)))),
    h('label',{class:'field'},h('span',{},'Name'),h('input',{type:'text',id:'layername',value:act0.name,on:{change:e=>{act0.name=e.target.value.trim()||act0.name;fillDrawer();save()}}}))));
  for(const l of[...doc.layers].reverse()){const th=layerThumb(l);
    d.append(h('div',{class:'layer'+(l.id===doc.active?' on':'')},button('',()=>{doc.active=l.id;sel.clear();if(focusLayer)focusLayer=l.id;drawOverlay();compose();fillDrawer();save()},{class:'pickl'}),
      iconButton(l.on?'eye':'eyeoff',l.on?'Hide':'Show',()=>{l.on=!l.on;sel.clear();drawOverlay();compose();fillDrawer();save()},l.on?'':'off'),iconButton(l.lock?'lock':'unlock',l.lock?'Unlock':'Lock',()=>{l.lock=!l.lock;sel.clear();drawOverlay();fillDrawer();save()},l.lock?'':'faint')));
    d.lastChild.firstChild.append(th,h('span',{},l.name,h('small',{},pct(l.op)+(l.blend!=='source-over'?' · '+(BLENDS.find(b=>b[0]===l.blend)||[0,l.blend])[1]:''))))}
  d.append(h('div',{class:'pair'},button('Select all on layer',()=>{sel.clear();selLayer=activeLayer();activeLayer().items.filter(i=>!(i.t==='s'&&BRUSHES[i.b]&&BRUSHES[i.b].erase)).forEach(i=>sel.add(i));prefs.tool='select';drawOverlay();buildAll()}),
    button('Clear layer',()=>{const l=activeLayer();if(l.lock||!l.items.length)return;changeItems([{layer:l,items:[]}]);sel.clear();redrawLayer(l);drawOverlay();fillDrawer();say('Layer cleared. Undo brings it back.')},{class:'danger'})))}

/* ---------- precision ---------- */
function precisionPanel(d){const again=()=>{render();drawOverlay();fillDrawer();save()};
  d.append(h('h3',{},'Grid'),chips([['none','None'],['dots','Dots'],['squares','Graph'],['lined','Lined'],['isometric','Isometric'],['triangle','Triangle'],['persp1','1-point'],['persp2','2-point'],['persp3','3-point']],doc.grid.type,v=>{doc.grid.type=v;doc.grid.vps=null;again()}));
  if(doc.grid.type.startsWith('persp'))d.append(button('Set the vanishing points from this view',()=>{doc.grid.vps=null;again()}));
  d.append(slider('Grid spacing',10,200,doc.grid.size,5,v=>fmtLen(v),v=>{doc.grid.size=v;drawBackground();compose();save()}),
    h('h3',{},'Scale: one 40-unit square stands for'),chips(SCALES.map((s,i)=>[i,s.l]),doc.scale,v=>{doc.scale=v;again()}),
    h('label',{class:'field'},h('span',{},'Drawing scale 1 :'),h('input',{type:'number',id:'ratio',min:1,max:10000,value:doc.ratio,on:{change:e=>{doc.ratio=Math.max(1,+e.target.value||1);again()}}})),
    toggle('Snap to points and grid',doc.snap,()=>{doc.snap=!doc.snap;again()}),toggle('Show sizes while drawing',doc.measure,()=>{doc.measure=!doc.measure;again()}),
    h('h3',{},'Shape guide'),chips([['','None'],['line','Straight'],['ellipse','Ellipse'],['rect','Rect']],doc.guide?doc.guide.type:'',v=>{setGuide(v);fillDrawer()}),
    h('p',{class:'small'},'Draw close to a guide and the line follows it. Drag the blue dot to move it, the white dots to size and turn it.'),
    h('h3',{},'Symmetry'),chips([['off','Off'],['v','Left and right'],['h','Top and bottom'],['quad','Four ways'],['radial','Radial']],doc.sym.mode,v=>{doc.sym.mode=v;if(v!=='off')doc.sym.c=toWorld(W/2,H/2);again()}));
  if(doc.sym.mode==='radial')d.append(slider('Segments',3,24,doc.sym.n,1,v=>v,v=>{doc.sym.n=v;drawOverlay();save()}))}

/* ---------- canvas and pen ---------- */
const ARTBOARDS=[['None',null],['A4',[1188,840]],['A3',[1680,1188]],['Phone',[390,844]],['Tablet',[1180,820]],['Desktop',[1440,900]],['Square',[1000,1000]]];
function canvasPanel(d){
  d.append(h('h3',{},'Paper'),chips(PAPERS.map((p,i)=>[i,p.n]),doc.paper,v=>{doc.paper=v;render();buildWheel();fillDrawer();save()}),
    h('h3',{},'Artboard'),chips(ARTBOARDS.map(a=>[a[0],a[0]]),doc.artboard?doc.artboard.name:'None',n=>{const a=ARTBOARDS.find(x=>x[0]===n)[1],c=toWorld(W/2,H/2);doc.artboard=a?{name:n,x:c.x-a[0]/2,y:c.y-a[1]/2,w:a[0],h:a[1]}:null;render();fillDrawer();save()}),
    h('h3',{},'Pen'),h('div',{class:'pentest',id:'pentest'},penInfo||'Touch the page with your pen to test it'),slider('Pressure feel',-1,1,prefs.curve,.05,v=>v<-.1?'Softer':v>.1?'Firmer':'Normal',v=>{prefs.curve=v;save()}),
    h('p',{class:'small'},'Tilt the pen to shade with pencils and chalk.'),
    h('h3',{},'One finger'),chips([['auto','Auto'],['draw','Draws'],['move','Moves the page']],prefs.finger,v=>{prefs.finger=v;save();fillDrawer()}),
    h('h3',{},'Screen'),chips([['right','Wheel on the left'],['left','Wheel on the right']],prefs.hand,v=>{prefs.hand=v;prefs.wheel={x:null,y:null,min:prefs.wheel.min};buildAll();fillDrawer();save()}),
    chips([['auto','Match device'],['light','Light'],['dark','Dark']],prefs.theme,v=>{prefs.theme=v;applyTheme();fillDrawer();save()}),
    h('div',{class:'pair'},button('Straighten page',()=>zoomTo(view.z,0)),button('Hide toolbars',present)))}
let hostTheme,themeSet=false;
function applyTheme(){const root=document.documentElement;
  if(prefs.theme==='auto'){if(themeSet){if(hostTheme)root.dataset.theme=hostTheme;else delete root.dataset.theme;themeSet=false}}
  else{if(!themeSet)hostTheme=root.dataset.theme;themeSet=true;root.dataset.theme=prefs.theme}
  if($('wheel').firstChild){buildWheel();if(drawerName)fillDrawer()}}
function present(){closeColour();closeDrawer();document.body.classList.add('present');$('unpresent').hidden=false}

/* ---------- objects ---------- */
function objStroke(pts,closed){const c=closed?[...pts,pts[0]]:pts;return{id:0,t:'s',b:'fixed',o:{},c:null,size:2,op:1,pts:poly(c.map(([x,y])=>({x,y}))),corners:c.map(([x,y])=>({x,y}))}}
function objRound(cx,cy,rx,ry,a0=0,a1=TAU){return{id:0,t:'s',b:'fixed',o:{},c:null,size:2,op:1,pts:ellipsePts(cx,cy,rx,ry,a0,a1)}}
const R=(x,y,w,h0)=>objStroke([[x,y],[x+w,y],[x+w,y+h0],[x,y+h0]],true);
/* sizes are real: one square of 40 units is 1 ft at the first scale */
const OBJECTS={
 'Door 3 ft':()=>[objStroke([[-60,0],[-60,-120]]),objRound(-60,0,120,120,-Math.PI/2,0),objStroke([[-75,0],[-60,0]]),objStroke([[60,0],[75,0]])],
 'Window 4 ft':()=>[R(-80,-12,160,24),objStroke([[-80,0],[80,0]])],
 'Chair':()=>[R(-30,-30,60,60),R(-30,-42,60,12)],
 'Table and 4 chairs':()=>[R(-80,-60,160,120),R(-58,-104,44,36),R(14,-104,44,36),R(-58,68,44,36),R(14,68,44,36)],
 'Bed 5 × 6.5 ft':()=>[R(-100,-130,200,260),R(-84,-118,74,44),R(10,-118,74,44),objStroke([[-100,-55],[100,-55]])],
 'Sofa 7 ft':()=>[R(-140,-60,280,120),R(-140,-60,280,30),R(-140,-30,32,90),R(108,-30,32,90),objStroke([[0,-30],[0,60]])],
 'WC':()=>[R(-30,-56,60,26),objRound(0,6,24,34)],
 'Basin':()=>[R(-40,-30,80,60),objRound(0,4,27,18)],
 'Stair flight':()=>[R(-70,-180,140,360),...Array.from({length:8},(_,i)=>objStroke([[-70,-140+i*40],[70,-140+i*40]])),objStroke([[0,160],[0,-150]]),objStroke([[-12,-132],[0,-152],[12,-132]])],
 'Tree':()=>{const out=[objRound(0,0,8,8)],pts=[];for(let i=0;i<=120;i++){const a=i/120*TAU,r=78+Math.abs(Math.sin(a*7))*16;pts.push([Math.cos(a)*r,Math.sin(a)*r])}out.push(objStroke(pts));return out},
 'Person 5 ft 8':()=>[objRound(0,-200,18,20),objStroke([[0,-180],[0,-80],[-22,0]]),objStroke([[0,-80],[22,0]]),objStroke([[-32,-100],[0,-160],[32,-100]])],
 'North arrow':()=>[objRound(0,0,44,44),objStroke([[0,-40],[18,30],[0,16],[-18,30]],true)],
 'Arrow':()=>[objStroke([[-80,0],[80,0]]),objStroke([[55,-18],[80,0],[55,18]])],
 'Phone screen':()=>[objRound(-155,-382,40,40,Math.PI,1.5*Math.PI),objStroke([[-155,-422],[155,-422]]),objRound(155,-382,40,40,1.5*Math.PI,TAU),objStroke([[195,-382],[195,382]]),objRound(155,382,40,40,0,Math.PI/2),objStroke([[155,422],[-155,422]]),objRound(-155,382,40,40,Math.PI/2,Math.PI),objStroke([[-195,382],[-195,-382]]),objStroke([[-55,-400],[55,-400]])],
 'Browser window':()=>[R(-360,-240,720,480),objStroke([[-360,-200],[360,-200]]),objRound(-340,-220,6,6),objRound(-320,-220,6,6),objRound(-300,-220,6,6)],
 'Button':()=>[R(-60,-20,120,40)],'Image box':()=>[R(-80,-60,160,120),objStroke([[-80,-60],[80,60]]),objStroke([[80,-60],[-80,60]])]};
function placeObject(items){const l=writable();if(!l)return;const c=toWorld(W/2,H/2),T=M.mul(M.move(c.x,c.y),M.about(0,0,1,1,-view.r)),add=items.map(i=>transformItem(i,T));addItems(add,l);sel.clear();selLayer=l;add.forEach(i=>sel.add(i));closeDrawer();drawOverlay();say('Drag to move it. Corners size it, the top dot turns it.')}
function objectPreview(items){const c=mk(160,120),b=unionBounds(items),k=Math.min(140/(b.x1-b.x0||1),100/(b.y1-b.y0||1)),g=c.getContext('2d'),base=[k,0,0,k,80-(b.x0+b.x1)/2*k,60-(b.y0+b.y1)/2*k],buf=mk(160,120);for(const it of items)paintItem(g,Object.assign({},it,{size:Math.max(it.size,1.6/k)}),base,buf);return c}
function libraryPanel(d){const grid=h('div',{class:'objects'});d.append(grid);
  for(const[n,make]of Object.entries(OBJECTS)){const items=make(),b=button('',()=>placeObject(make()),{class:'object','data-object':n});b.append(objectPreview(items),h('span',{},n));grid.append(b)}
  d.append(h('h3',{},'My objects'));if(!prefs.objects.length)d.append(h('p',{class:'small'},'Select part of a drawing and tap Keep as object.'));
  const mine=h('div',{class:'objects'});d.append(mine);prefs.objects.forEach((o,i)=>{const b=button('',()=>placeObject(o.items),{class:'object'});b.append(objectPreview(o.items),h('span',{},o.name));mine.append(h('div',{},b,button('Remove',()=>{prefs.objects.splice(i,1);save();fillDrawer()},{class:'tiny danger'})))})}

/* ---------- tool strip and the instrument wheel ---------- */
const TOOLSTRIP=['select','pick','nudge','|','line','box','ellipse','dim','|','fill','bucket','text','eyedrop','|','pan'];
function buildStrip(){const s=$('strip');s.textContent='';for(const id of TOOLSTRIP)s.append(id==='|'?sep():iconButton(id,BRUSHES[id].name,()=>{prefs.tool=prefs.tool===id?null:id;if(id!=='select'&&id!=='pick'){sel.clear();drawOverlay()}buildAll();if(prefs.tool)say(BRUSHES[id].name);save()},prefs.tool===id?'on':''));thumb(s,'strip')}
function toolArt(parent,id){const g=sv(parent,'g',{class:'tool'});for(const[c,d]of TIPS[tipOf(BRUSHES[id])])sv(g,'path',{d,class:'t-'+c});return g}
let wheelWas=null;
function wheelMotion(now){const s=$('wheel');if(wheelWas!=null&&wheelWas!==now&&!calm()){
    const go=(i,a,b)=>{const t=s.querySelector(`[data-slot="${i}"] .tool`);t&&t.animate([{transform:`translateY(${a}px) scale(1.25)`},{transform:`translateY(${b}px) scale(1.25)`}],{duration:280,easing:'cubic-bezier(.3,1.4,.5,1)'})};
    if(wheelWas>=0)go(wheelWas,-134,-124);if(now>=0)go(now,-124,-134)}wheelWas=now}
function buildWheel(){const host=$('wheel'),curId=curTool(),cur=brushOf(curId),C=144,step=TAU/8;host.textContent='';
  const s=document.createElementNS(NS,'svg');s.setAttribute('viewBox','0 0 288 288');s.style.setProperty('--c',curColour());host.append(s);
  sv(s,'circle',{cx:C,cy:C,r:142,class:'plate'});
  const wedges=sv(s,'g',{}),arts=sv(s,'g',{});
  prefs.slots.forEach((bid,i)=>{const a=-Math.PI/2+i*step-step/2,on=!prefs.tool&&prefs.slot===i,br=brushOf(bid),g=sv(wedges,'g',{role:'button',tabindex:0,'aria-label':'Slot '+(i+1)+': '+br.name,'data-slot':i});
    sv(g,'title',{},br.name);sv(g,'path',{d:arcPath(C,84,138,a+(on?.03:0),a+step-(on?.03:0)),class:'seg'+(on?' on':'')});
    const holder=sv(arts,'g',{transform:`translate(144 144) rotate(${i*45})`,class:'holder'+(on?' on':''),'data-slot':i});toolArt(holder,bid);
    const pickSlot=()=>{const again=on;prefs.tool=null;prefs.slot=i;sel.clear();drawOverlay();buildAll();if(again)openDrawer('brushes');else if(drawerName==='brushes')fillDrawer();save()};
    g.addEventListener('pointerdown',e=>{e.preventDefault();closePopover();pickSlot()});g.addEventListener('keydown',e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();pickSlot()}})});
  sv(s,'circle',{cx:C,cy:C,r:84,class:'disc'});
  [['size','Size',1,200,v=>Math.round(v),v=>Math.log2(v)/Math.log2(200)],['op','Opacity',.05,1,pct,v=>v],['sm','Smooth',0,100,v=>Math.round(v)+'%',v=>v/100]].forEach(([key,name,min,max,fmt,frac],i)=>{
    const mid=-Math.PI/2+i*TAU/3,a0=mid-Math.PI*50/180,a1=mid+Math.PI*50/180,g=sv(s,'g',{role:'slider',tabindex:0,'aria-label':name,'data-dial':key});
    const p=(a,r)=>(C+r*Math.cos(a)).toFixed(2)+' '+(C+r*Math.sin(a)).toFixed(2),track=`M${p(a0,76)} A76 76 0 0 1 ${p(a1,76)}`;
    sv(g,'path',{d:arcPath(C,38,83,mid-TAU/6+.01,mid+TAU/6-.01),class:'dial'});
    sv(g,'path',{d:track,class:'gt'});const val=sv(g,'path',{d:track,class:'gv',pathLength:100});
    const x=C+53*Math.cos(mid),y=C+53*Math.sin(mid);sv(g,'text',{x,y:y-3,'text-anchor':'middle',class:'k'},name);
    const out=sv(g,'text',{x,y:y+12,'text-anchor':'middle',class:'v'},fmt(cur[key]));
    const show=v=>{out.textContent=fmt(v);val.setAttribute('stroke-dasharray',clamp(frac(v),0,1)*100+' 200');val.style.opacity=frac(v)<.005?0:1};show(cur[key]);
    const put=v=>{v=clamp(v,min,max);setBrush(curId,key,v);show(v)};
    g.addEventListener('pointerdown',e=>{e.preventDefault();e.stopPropagation();closePopover();try{g.setPointerCapture(e.pointerId)}catch(x0){}const y0=e.clientY,v0=brushOf(curId)[key];let moved=false;
      const mv=m=>{if(Math.abs(m.clientY-y0)>4)moved=true;if(moved){const d=(y0-m.clientY)/220;put(key==='size'?v0*Math.pow(2,d*4):v0+d*(max-min))}};
      const end=()=>{g.removeEventListener('pointermove',mv);g.removeEventListener('pointerup',end);g.removeEventListener('pointercancel',end);if(!moved)openPopover(p2=>p2.append(slider(name,min,max,brushOf(curId)[key],key==='op'?.01:1,fmt,put)),e.clientX-130,e.clientY-70)};
      g.addEventListener('pointermove',mv);g.addEventListener('pointerup',end);g.addEventListener('pointercancel',end)});
    g.addEventListener('keydown',e=>{const k=e.key==='ArrowUp'?1:e.key==='ArrowDown'?-1:0;if(k){e.preventDefault();put(brushOf(curId)[key]+k*(max-min)/50)}})});
  const dot=sv(s,'g',{role:'button',tabindex:0,'aria-label':'Colour',class:'dot'});sv(dot,'circle',{cx:C,cy:C,r:34.5,class:'ring2'});sv(dot,'circle',{cx:C,cy:C,r:33,class:'ring1'});sv(dot,'circle',{cx:C,cy:C,r:30,fill:curColour()});
  dot.addEventListener('pointerdown',e=>{e.preventDefault();e.stopPropagation();openColour()});dot.addEventListener('keydown',e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();openColour()}});
  wheelMotion(prefs.tool?-1:prefs.slot);
  /* the name under the wheel, and the folded wheel */
  const cap=$('wname'),cb=BRUSHES[curId];cap.textContent='';cap.append(h('span',{},cb.name),cb.tool?h('i',{class:'capicon',html:icon(curId,20)}):preview(curId,72,24),h('i',{class:'chev',html:icon('chevron',16)}));
  const puck=$('puck');puck.textContent='';const ps=document.createElementNS(NS,'svg');ps.setAttribute('viewBox','0 0 72 72');ps.style.setProperty('--c',curColour());puck.append(ps);
  sv(ps,'circle',{cx:36,cy:36,r:24,fill:curColour(),class:'puckdot'});
  if(!prefs.tool){const g=sv(ps,'g',{transform:'translate(20 20) rotate(-45) scale(.95)',class:'puckart'});toolArt(g,prefs.slots[prefs.slot])}}
function placeWheel(){const w=$('wheelbox'),p=prefs.wheel,phone=W<=620;if(p.min==null)p.min=phone;w.classList.toggle('min',!!p.min);
  const ww=p.min?72:288,wh=p.min?72:340,low=phone?72:12,x=p.x==null?(prefs.hand==='left'?W-ww-12:12):p.x,y=p.y==null?H-wh-low:p.y,k=phone&&!p.min?.82:1;
  w.style.left=clamp(x,4,Math.max(4,W-ww*k-4))+'px';w.style.top=clamp(y,phone?66:68,Math.max(66,H-wh-(phone?low:12)))+'px';
  $('strip').classList.toggle('right',prefs.hand!=='left');document.body.classList.toggle('lefty',prefs.hand==='left')}
function buildAll(){buildStrip();buildWheel();placeWheel()}
function updateZoom(){$('bZoom').textContent=Math.round(view.z*100)+'%';const deg=Math.round(view.r*180/Math.PI);$('bRot').hidden=!deg;$('bRot').textContent=deg+'°'}
const PANELS=[['brush','brushes','Brushes'],['layers','layers','Layers'],['ruler','precision','Precision'],['library','library','Objects'],['canvas','canvas','Canvas and pen']];
/* 1× or 2× for the copy button */
const markCopyScale=()=>{const b=$('bCopyScale');if(b)b.textContent=(prefs.copyScale===2?2:1)+'×'};
function copyMenu(p){p.append(h('h3',{class:'first'},'Copy to clipboard at'));
  for(const n of[1,2]){const plan=copyPlan(n);p.append(h('button',{type:'button',class:'row-btn'+((prefs.copyScale===2?2:1)===n?' on':''),'data-copy':n,on:{click:()=>{prefs.copyScale=n;save();markCopyScale();closePopover();copyDrawing()}}},
    h('b',{},n+'× '+(n===1?'screen resolution':'twice the screen')),h('small',{},plan?plan.w+' × '+plan.h+' pixels':'Draw something first')))}}
function initUI(){
  initColour();
  const opener=([ic,name,label])=>h('button',{type:'button',class:'ib','data-open':name,'data-tip':label,'aria-label':label,html:icon(ic),on:{click:()=>openDrawer(name)}});
  $('tl').append(iconButton('gallery','My sketches',openGallery),h('input',{id:'title',type:'text','aria-label':'Name of this sketch',on:{change:e=>{doc.name=e.target.value.trim()||'Untitled sketch';save()}}}),sep(),opener(['import','imports','Import']),opener(['export','exports','Export']),sep(),
    iconButton('clipboard','Copy to clipboard',copyDrawing,'copyout'),h('button',{type:'button',id:'bCopyScale','aria-label':'Size of the copy',on:{click:e=>{const r=e.currentTarget.getBoundingClientRect();if(!$('pop').hidden){closePopover();return}openPopover(copyMenu,r.left-60,r.bottom+12)}}}));
  markCopyScale();
  $('tr').append(...PANELS.map(opener));
  $('history').append(iconButton('undo','Undo',doUndo),iconButton('redo','Redo',doRedo),sep(),iconButton('fit','Show everything',fitAll),h('button',{type:'button',id:'bZoom','aria-label':'Back to 100%',on:{click:()=>zoomTo(1,view.r)}}),h('button',{type:'button',id:'bRot','aria-label':'Straighten the page',on:{click:()=>zoomTo(view.z,0)}}),iconButton('full','Hide the toolbars',present));
  for(const[a,ic,l]of[['del','trash','Delete'],['copy','copy','Duplicate'],['fliph','flipx','Flip sideways'],['flipv','flipy','Flip upside down'],['colour','recolour','Recolour'],['layer','newlayer','Move to a new layer'],['object','keep','Keep as object']])
    $('selbar').append(iconButton(ic,l,()=>selAction(a),a==='del'?'danger':''));
  $('selbar').append(sep(),button('Done',()=>selAction('done'),{class:'primary'}));
  $('unpresent').addEventListener('click',()=>{document.body.classList.remove('present');$('unpresent').hidden=true});
  $('wname').addEventListener('click',()=>openDrawer('brushes'));
  const grip=$('grip');grip.innerHTML=icon('grip',20);
  const fold=()=>{const w=$('wheelbox'),before=w.offsetHeight,top=w.getBoundingClientRect().top;prefs.wheel.min=!prefs.wheel.min;if(prefs.wheel.y!=null)prefs.wheel.y=top+before-(prefs.wheel.min?72:340);closePopover();placeWheel()};
  grip.addEventListener('pointerdown',e=>{e.preventDefault();grip.setPointerCapture(e.pointerId);const b=$('wheelbox').getBoundingClientRect(),dx=e.clientX-b.left,dy=e.clientY-b.top,x0=e.clientX,y0=e.clientY;let moved=false;
    const mv=m=>{if(Math.hypot(m.clientX-x0,m.clientY-y0)>5)moved=true;if(moved){prefs.wheel.x=m.clientX-dx;prefs.wheel.y=m.clientY-dy;placeWheel()}};
    const end=()=>{grip.removeEventListener('pointermove',mv);grip.removeEventListener('pointerup',end);if(!moved)fold();save()};grip.addEventListener('pointermove',mv);grip.addEventListener('pointerup',end)});
  grip.addEventListener('keydown',e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();fold();save()}});
  $('textin').addEventListener('blur',placeText);$('textin').addEventListener('keydown',e=>{if(e.key==='Escape'){$('textin').hidden=true}else if(e.key==='Enter'&&!e.shiftKey){e.preventDefault();e.target.blur()}})}
