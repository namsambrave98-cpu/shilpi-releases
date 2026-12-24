'use strict';
/* start up, keys, and drawings from the first test */
function fromFirstTest(){let old=null;try{old=JSON.parse(localStorage.getItem('sketch-test-v1'))}catch(e){}if(!old||!old.items||!old.items.length)return null;
  const d=newDoc('From the first test'),brush={pen:'dynamic',fine:'fixed',pencil:'hb',marker:'highlight',spray:'spray'},byId=new Map();
  d.paper=[0,1,4,5][old.paper]||0;
  d.layers=(old.layers||[{id:1,name:'Layer 1',on:true}]).map(l=>{const n={id:l.id,name:l.name,on:l.on,lock:false,op:1,blend:'source-over',items:[]};byId.set(l.id,n);return n});
  d.next=old.next||1000;d.active=d.layers[d.layers.length-1].id;
  for(const it of old.items){const l=byId.get(it.layer)||d.layers[0],c=it.colour||null,op=it.op==null?1:it.op;
    if(brush[it.kind])l.items.push({id:it.id,t:'s',b:brush[it.kind],o:{},c,op,size:it.size,pts:it.pts,corners:it.corners});
    else if(it.kind==='fill')l.items.push({id:it.id,t:'fill',c,op,pts:it.pts});
    else if(it.kind==='text')l.items.push({id:it.id,t:'text',text:it.text,size:it.size,c,op,m:[1,0,0,1,it.x,it.y]});
    else if(it.kind==='img'){const id='a'+it.id;d.assets[id]=it.src;l.items.push({id:it.id,t:'img',src:id,w:it.w,h:it.h,m:[1,0,0,1,it.x,it.y],op:1})}
    else if(it.kind==='frame'){const{x,y,w,h:hh}=it;l.items.push({id:it.id,t:'s',b:'fixed',o:{},c,op:1,size:2,pts:poly([{x,y},{x:x+w,y},{x:x+w,y:y+hh},{x,y:y+hh},{x,y}])})}}
  d.view=old.view||null;return d}
function keys(e){const tag=e.target.tagName;if(tag==='INPUT'||tag==='TEXTAREA'||tag==='SELECT')return;const k=e.key.toLowerCase(),mod=e.ctrlKey||e.metaKey;
  if(mod&&k==='z'){e.preventDefault();e.shiftKey?doRedo():doUndo()}else if(mod&&k==='y'){e.preventDefault();doRedo()}
  else if(mod&&k==='d'){e.preventDefault();selAction('copy')}
  else if(mod&&k==='c'){e.preventDefault();copyDrawing()}
  else if((e.key==='Delete'||e.key==='Backspace')&&sel.size)selAction('del')
  else if(e.key==='Escape'){sel.clear();prefs.tool=null;closePopover();closeColour();closeDrawer();$('gallery').hidden=true;document.body.classList.remove('present');$('unpresent').hidden=true;buildAll();drawOverlay()}
  else if(e.key===' '){e.preventDefault();spaceDown=true}
  else if(!mod){const pick={b:()=>{prefs.tool=null;prefs.slot=0},e:()=>{prefs.tool=null;prefs.slots[prefs.slot]='eraser'},v:()=>{prefs.tool='select'},l:()=>{prefs.tool='line'},r:()=>{prefs.tool='box'},t:()=>{prefs.tool='text'},m:()=>{prefs.tool='dim'}}[k];
    if(pick){pick();buildAll()}
    else if(k==='['||k===']'){const id=curTool(),s=brushOf(id).size;setBrush(id,'size',clamp(s*(k===']'?1.15:1/1.15),1,200));buildWheel()}}}
async function start(){db=await openDB();
  let saved=null,last=null;try{saved=await tx('meta','readonly',s=>s.get('prefs'));last=await tx('meta','readonly',s=>s.get('last'))}catch(e){}
  if(saved)Object.assign(prefs,saved);
  let d=null;try{if(last)d=await tx('docs','readonly',s=>s.get(last))}catch(e){}
  const fresh=!d;if(!d)d=fromFirstTest()||newDoc('My first sketch');
  initUI();document.querySelectorAll('[data-icon]').forEach(e=>e.innerHTML=icon(e.dataset.icon));applyTheme();resize();openDoc(d);$('hint').hidden=!fresh;
  $('bHintClose').addEventListener('click',()=>{$('hint').hidden=true});
  overC.addEventListener('pointerdown',down);overC.addEventListener('pointermove',move);overC.addEventListener('pointerup',up);overC.addEventListener('pointercancel',up);
  overC.addEventListener('pointerleave',()=>{hover=null;drawOverlay()});
  overC.addEventListener('wheel',onWheel,{passive:false});overC.addEventListener('contextmenu',e=>e.preventDefault());
  addEventListener('keydown',keys);addEventListener('keyup',e=>{if(e.key===' ')spaceDown=false});
  addEventListener('resize',()=>{resize();placeWheel();if(CW.open)cwPlace();drawOverlay()});
  addEventListener('paste',e=>{for(const i of e.clipboardData.items)if(i.kind==='file'){takeFile(i.getAsFile());return}});
  addEventListener('dragover',e=>e.preventDefault());addEventListener('drop',e=>{e.preventDefault();takeFile(e.dataTransfer.files[0])});
  if(fresh)save();document.body.classList.add('ready')}
start();
