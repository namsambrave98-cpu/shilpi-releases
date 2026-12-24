'use strict';
/* bringing files in, sending drawings out, and the shelf of sketches */
let downloads=null;
(async()=>{try{downloads=window.claude&&await window.claude.use('downloads')}catch(e){downloads=null}})();
async function give(name,data){
  if(!downloads){const u=URL.createObjectURL(data instanceof Blob?data:new Blob([data])),a=document.createElement('a');a.href=u;a.download=name;document.body.append(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(u),60000);say('Saved '+name+' to your downloads');return}
  try{await downloads.save({filename:name,data});say('Saved '+name)}catch(e){say(e&&e.code==='declined'?'Not saved':'Could not save the file here'+(e&&e.code?' ('+e.code+')':''))}}
/* the drawing on the clipboard, to paste into a chat: the selection, else the artboard, else everything.
   1× gives its longer side as many pixels as the screen has (never fewer than Full HD), 2× twice that. */
const screenLong=()=>Math.max(1920,Math.round(Math.max(screen.width,screen.height)*(window.devicePixelRatio||1)));
function copyPlan(n){let box=null;const art=doc.artboard,b=sel.size?unionBounds([...sel]):null;
  if(b)box={x0:b.x0-30,y0:b.y0-30,x1:b.x1+30,y1:b.y1+30};else if(art)box={x0:art.x,y0:art.y,x1:art.x+art.w,y1:art.y+art.h};
  else{const a=unionBounds(allItems());if(a)box={x0:a.x0-30,y0:a.y0-30,x1:a.x1+30,y1:a.y1+30}}
  if(!box)return null;const bw=box.x1-box.x0,bh=box.y1-box.y0,k=Math.min(screenLong()*n/Math.max(bw,bh),8*n,8192/Math.max(bw,bh));
  return{box,k,w:Math.floor(bw*k),h:Math.floor(bh*k)}}
async function copyDrawing(){const plan=copyPlan(prefs.copyScale===2?2:1);if(!plan){say('Draw something first');return}
  if(!navigator.clipboard||!window.ClipboardItem){say('Copying is not available here. Use Export instead.');return}
  try{const png=(async()=>{await assetsReady();return blobOf(renderArea(plan.box,plan.k,{bg:withPaper,grid:withGrid}),'image/png')})();
    await navigator.clipboard.write([new ClipboardItem({'image/png':png})]);say('Copied '+plan.w+' × '+plan.h+'. Paste it into WhatsApp or Claude.')}
  catch(e){say('Could not copy the picture here. Use Export instead.')}}
const busy=t=>{const b=$('busy');b.hidden=!t;b.textContent=t||''};
function pickFile(accept,fn){const f=$('file');f.accept=accept;f.onchange=()=>{const x=f.files[0];f.value='';if(x)fn(x)};f.click()}
const readURL=b=>new Promise((res,rej)=>{const r=new FileReader();r.onload=()=>res(r.result);r.onerror=()=>rej(r.error);r.readAsDataURL(b)});

function placeImage(canvas,layer,name){const id='a'+nid(),c=canvas,alpha=name!=='photo';doc.assets[id]=alpha?c.toDataURL('image/png'):c.toDataURL('image/jpeg',.88);images.set(id,{ready:true,img:c,done:Promise.resolve()});return id}
async function addPicture(file){try{const bm=await createImageBitmap(file),k=Math.min(1,2400/Math.max(bm.width,bm.height)),c=mk(bm.width*k,bm.height*k);c.getContext('2d').drawImage(bm,0,0,c.width,c.height);
    const src=placeImage(c,null,/jpe?g/i.test(file.type)?'photo':'image'),mid=toWorld(W/2,H/2),f=Math.min(1,W*.7/view.z/c.width,H*.7/view.z/c.height),m=M.mul(M.move(mid.x,mid.y),M.mul(M.about(0,0,f,f,-view.r),M.move(-c.width/2,-c.height/2)));
    const l={id:nid(),name:(file.name||'Picture').replace(/\.\w+$/,''),on:true,lock:false,op:1,blend:'source-over',items:[{id:nid(),t:'img',src,w:c.width,h:c.height,m,op:1}]};
    changeLayers(()=>{const at=doc.layers.indexOf(activeLayer());doc.layers.splice(at,0,l)});render();refreshPanels();say('Picture placed under your layer. Draw on top of it.')}
  catch(e){say('That picture could not be opened')}}
async function addPDF(file){try{busy('Opening the PDF…');if(!window.pdfjsLib){const load=src=>new Promise((res,rej)=>{const s=document.createElement('script');s.src=src;s.onload=res;s.onerror=rej;document.head.append(s)});const at='https://cdnjs.cloudflare.com/ajax/libs/pdf.js/3.11.174/';await load(at+'pdf.min.js');await load(at+'pdf.worker.min.js')}
    const pdf=await window.pdfjsLib.getDocument({data:await file.arrayBuffer(),isEvalSupported:false}).promise,n=Math.min(pdf.numPages,12),mid=toWorld(W/2,H/2),layers=[];let x=mid.x;
    for(let i=1;i<=n;i++){busy('Page '+i+' of '+n+'…');const page=await pdf.getPage(i),v1=page.getViewport({scale:1}),vp=page.getViewport({scale:Math.min(3,2200/Math.max(v1.width,v1.height))}),c=mk(vp.width,vp.height),g=c.getContext('2d');g.fillStyle='#fff';g.fillRect(0,0,c.width,c.height);await page.render({canvasContext:g,viewport:vp}).promise;
      const src=placeImage(c,null,'photo'),f=v1.width*1.4/c.width;if(i===1)x=mid.x-c.width*f/2;layers.push({id:nid(),t:'img',src,w:c.width,h:c.height,m:[f,0,0,f,x,mid.y-c.height*f/2],op:1});x+=c.width*f+40}
    const l={id:nid(),name:file.name.replace(/\.pdf$/i,''),on:true,lock:false,op:1,blend:'source-over',items:layers};changeLayers(()=>doc.layers.splice(0,0,l));render();refreshPanels();say(pdf.numPages>n?'Placed the first '+n+' pages':'PDF placed under your layers')}
  catch(e){say('That PDF could not be opened')}busy()}
async function addProcreate(file){try{busy('Opening '+file.name+'…');const r=await readProcreate(await file.arrayBuffer(),(a,b)=>busy('Reading layer '+a+' of '+b+'…'));
    if(!r.layers.length)throw new Error('No layers found');await saveNow();
    const d=newDoc(file.name.replace(/\.procreate$/i,''));openDoc(d);d.layers=[];d.grid.type='none';
    for(const l of r.layers){const c=l.canvas,id='a'+nid();d.assets[id]=c.toDataURL('image/png');images.set(id,{ready:true,img:c,done:Promise.resolve()});d.layers.push({id:nid(),name:l.name,on:l.on,lock:false,op:l.op,blend:l.blend,items:l.tiles?[{id:nid(),t:'img',src:id,w:c.width,h:c.height,m:[1,0,0,1,-c.width/2,-c.height/2],op:1}]:[]})}
    d.active=d.layers[d.layers.length-1].id;d.artboard={name:'Procreate canvas',x:-r.width/2,y:-r.height/2,w:r.width,h:r.height};fitAll();refreshPanels();$('title').value=d.name;save();
    say(r.layers.length+' layers opened'+(r.warnings.length?'. '+r.warnings.join('. '):''))}
  catch(e){say('Could not open that Procreate file. '+(e&&e.message||''))}busy()}
async function addWorkspace(file){try{const d=JSON.parse(await file.text());if(!d||!Array.isArray(d.layers)||!d.layers.length)throw 0;await saveNow();const base=newDoc(d.name);openDoc(Object.assign(base,d,{id:base.id}));save()}catch(e){say('That is not a sketch workspace file')}}
function takeFile(f){if(!f)return;if(/\.procreate$/i.test(f.name))addProcreate(f);else if(/\.pdf$/i.test(f.name))addPDF(f);else if(/\.json$/i.test(f.name))addWorkspace(f);else if(f.type.startsWith('image/'))addPicture(f);else say('That file type is not supported yet')}
function importPanel(d){const row=(t,sub,fn)=>d.append(h('button',{type:'button',class:'row-btn','data-import':t,on:{click:fn}},h('b',{},t),h('small',{},sub)));
  row('Procreate file','Opens as a new sketch with its layers',()=>pickFile('',addProcreate));
  row('Picture','PNG or JPEG, placed under your layer',()=>pickFile('image/*',addPicture));
  row('PDF','Up to 12 pages, to draw over',()=>pickFile('.pdf,application/pdf',addPDF));
  row('Workspace file','A sketch saved from here',()=>pickFile('.json,application/json',addWorkspace));
  d.append(h('p',{class:'small'},'You can also paste a picture, or drop a file onto the page.'))}

/* ---------- export ---------- */
let region='all',withPaper=true,withGrid=false;
function regionBox(){if(region==='screen')return visibleWorld();if(region==='art'&&doc.artboard){const a=doc.artboard;return{x0:a.x,y0:a.y,x1:a.x+a.w,y1:a.y+a.h}}
  const b=unionBounds(region==='sel'&&sel.size?[...sel]:allItems());return b?{x0:b.x0-30,y0:b.y0-30,x1:b.x1+30,y1:b.y1+30}:null}
async function picture(bg){const box=regionBox();if(!box){say('Draw something first');return null}await assetsReady();const k=Math.min(2,4096/Math.max(box.x1-box.x0,box.y1-box.y0));return{box,k,canvas:renderArea(box,k,{bg,grid:withGrid})}}
const safeName=()=>(doc.name||'sketch').replace(/[^\w\- ]+/g,'').trim().slice(0,40)||'sketch';
const blobOf=(c,type,q)=>new Promise(res=>c.toBlob(res,type,q));
function toPDF(jpg,w,h0){const enc=new TextEncoder(),parts=[],off=[];let len=0;const put=x=>{const b=typeof x==='string'?enc.encode(x):x;parts.push(b);len+=b.length};const obj=(n,body)=>{off[n]=len;put(n+' 0 obj\n');body();put('\nendobj\n')};
  const pw=w*.75,ph=h0*.75,content=`q ${pw.toFixed(2)} 0 0 ${ph.toFixed(2)} 0 0 cm /I Do Q`;put('%PDF-1.4\n');
  obj(1,()=>put('<</Type/Catalog/Pages 2 0 R>>'));obj(2,()=>put('<</Type/Pages/Kids[3 0 R]/Count 1>>'));obj(3,()=>put(`<</Type/Page/Parent 2 0 R/MediaBox[0 0 ${pw.toFixed(2)} ${ph.toFixed(2)}]/Resources<</XObject<</I 4 0 R>>>>/Contents 5 0 R>>`));
  obj(4,()=>{put(`<</Type/XObject/Subtype/Image/Width ${w}/Height ${h0}/ColorSpace/DeviceRGB/BitsPerComponent 8/Filter/DCTDecode/Length ${jpg.length}>>\nstream\n`);put(jpg);put('\nendstream')});
  obj(5,()=>put(`<</Length ${content.length}>>\nstream\n${content}\nendstream`));
  const x=len;put('xref\n0 6\n0000000000 65535 f \n');for(let i=1;i<=5;i++)put(String(off[i]).padStart(10,'0')+' 00000 n \n');put(`trailer\n<</Size 6/Root 1 0 R>>\nstartxref\n${x}\n%%EOF`);return new Blob(parts,{type:'application/pdf'})}
const PSD_BLEND={'source-over':'norm',multiply:'mul ',screen:'scrn',overlay:'over',darken:'dark',lighten:'lite','color-dodge':'div ','color-burn':'idiv','hard-light':'hLit','soft-light':'sLit',difference:'diff',exclusion:'smud',lighter:'lddg',hue:'hue ',saturation:'sat ',color:'colr',luminosity:'lum '};
function toPSD(width,height,layers,merged){const parts=[];const bytes=a=>parts.push(a instanceof Uint8Array?a:new Uint8Array(a)),u16=v=>bytes([v>>8&255,v&255]),u32=v=>bytes([v>>>24&255,v>>>16&255,v>>>8&255,v&255]),str=s=>bytes(new TextEncoder().encode(s));
  const size=()=>parts.reduce((n,p)=>n+p.length,0),n=width*height;
  str('8BPS');u16(1);bytes([0,0,0,0,0,0]);u16(4);u32(height);u32(width);u16(8);u16(3);u32(0);u32(0);
  const records=[];for(const l of layers){const name=new TextEncoder().encode(l.name).subarray(0,63),pad=(name.length+1+3)&~3;records.push({l,name,pad,extra:4+4+pad})}
  const recLen=records.reduce((s,r)=>s+16+2+4*6+4+4+4+4+r.extra,0),chanLen=layers.length*4*(2+n);let info=2+recLen+chanLen;const odd=info&1;info+=odd;
  u32(4+info+4);u32(info);u16(layers.length);
  for(const r of records){u32(0);u32(0);u32(height);u32(width);u16(4);for(const id of[-1,0,1,2]){u16(id&65535);u32(2+n)}str('8BIM');str(PSD_BLEND[r.l.blend]||'norm');bytes([Math.round(r.l.op*255),0,r.l.on?0:2,0]);u32(r.extra);u32(0);u32(0);const p=new Uint8Array(r.pad);p[0]=r.name.length;p.set(r.name,1);bytes(p)}
  for(const r of records){const d=r.l.canvas.getContext('2d').getImageData(0,0,width,height).data;for(const c of[3,0,1,2]){u16(0);const plane=new Uint8Array(n);for(let i=0;i<n;i++)plane[i]=d[i*4+c];bytes(plane)}}
  if(odd)bytes([0]);u32(0);
  const d=merged.getContext('2d').getImageData(0,0,width,height).data;u16(0);for(const c of[0,1,2,3]){const plane=new Uint8Array(n);for(let i=0;i<n;i++)plane[i]=d[i*4+c];bytes(plane)}
  return new Blob(parts,{type:'application/octet-stream'})}
const xml=t=>String(t).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const inBox=(it,box)=>{const b=boundsOf(it);return!(b.x1<box.x0||b.x0>box.x1||b.y1<box.y0||b.y0>box.y1)};
const isLine=it=>it.t==='s'&&!BRUSHES[it.b].erase;
function toSVG(box){const n=v=>+v.toFixed(1),w=box.x1-box.x0,h0=box.y1-box.y0;let out='';
  for(const l of doc.layers){if(!l.on)continue;out+=`<g id="layer-${l.id}" data-name="${xml(l.name)}" opacity="${l.op}">`;
    for(const it of l.items){if(!inBox(it,box))continue;const c=it.c||paper().ink,o=it.op==null?1:it.op;
      if(isLine(it)){const d=it.pts.map((p,i)=>(i?'L':'M')+n(p.x)+' '+n(p.y)).join('');out+=`<path d="${d}" fill="none" stroke="${c}" stroke-width="${n(it.size)}" stroke-linecap="round" stroke-linejoin="round" opacity="${o}"/>`}
      else if(it.t==='fill')out+=`<path d="${it.pts.map((p,i)=>(i?'L':'M')+n(p.x)+' '+n(p.y)).join('')}Z" fill="${c}" opacity="${o}"/>`;
      else if(it.t==='text')out+=`<g transform="matrix(${it.m.join(' ')})" fill="${c}" font-family="sans-serif" font-size="${n(it.size)}">${it.text.split('\n').map((t,i)=>`<text x="0" y="${n(it.size*(.85+i*1.25))}">${xml(t)}</text>`).join('')}</g>`;
      else if(it.t==='img'){const src=doc.assets[it.src];if(typeof src==='string')out+=`<image transform="matrix(${it.m.join(' ')})" width="${it.w}" height="${it.h}" href="${src}" opacity="${o}"/>`}
      else if(it.t==='dim')out+=`<path d="M${n(it.a.x)} ${n(it.a.y)}L${n(it.b.x)} ${n(it.b.y)}" stroke="${c}" stroke-width="1.2"/><text x="${n((it.a.x+it.b.x)/2)}" y="${n((it.a.y+it.b.y)/2-5)}" text-anchor="middle" font-size="13" font-family="sans-serif" fill="${c}">${xml(fmtLen(Math.hypot(it.b.x-it.a.x,it.b.y-it.a.y)))}</text>`}
    out+='</g>'}
  return`<svg xmlns="http://www.w3.org/2000/svg" viewBox="${n(box.x0)} ${n(box.y0)} ${n(w)} ${n(h0)}" width="${n(w)}" height="${n(h0)}">${withPaper?`<rect x="${n(box.x0)}" y="${n(box.y0)}" width="${n(w)}" height="${n(h0)}" fill="${paper().bg}"/>`:''}${out}</svg>`}
/* DXF in real units: inches for the foot scales, millimetres for the metric ones */
function toDXF(box){const s=SCALES[doc.scale],k=(s.u==='ft'?s.v*12:s.v)*doc.ratio/CELL,f=v=>(v*k).toFixed(3),out=['0','SECTION','2','HEADER','9','$INSUNITS','70',s.u==='ft'?'1':'4','0','ENDSEC','0','SECTION','2','ENTITIES'];
  for(const l of doc.layers){if(!l.on)continue;const name=l.name.replace(/[^\w\- ]+/g,'_').slice(0,31)||'Layer';
    for(const it of l.items){if(!inBox(it,box))continue;const poly0=(pts,closed)=>{out.push('0','POLYLINE','8',name,'66','1','70',closed?'1':'0');for(const p of pts)out.push('0','VERTEX','8',name,'10',f(p.x),'20',f(-p.y));out.push('0','SEQEND','8',name)};
      if(isLine(it))poly0(it.corners&&it.pts.length>2&&it.corners.length===2?it.corners:it.pts,false);else if(it.t==='fill')poly0(it.pts,true);else if(it.t==='dim')poly0([it.a,it.b],false);
      else if(it.t==='text'){const ang=-Math.atan2(it.m[1],it.m[0])*180/Math.PI;it.text.split('\n').forEach((t,i)=>{const p=M.at(it.m,0,it.size*(.85+i*1.25));out.push('0','TEXT','8',name,'10',f(p.x),'20',f(-p.y),'40',f(it.size*.7*M.scaleOf(it.m)),'1',t,'50',ang.toFixed(2))})}}}
  out.push('0','ENDSEC','0','EOF');return out.join('\n')}
async function exportAs(kind){try{busy('Preparing…');const name=safeName();
    if(kind==='png'){const p=await picture(withPaper);if(p)await give(name+'.png',await blobOf(p.canvas,'image/png'))}
    else if(kind==='jpg'){const p=await picture(true);if(p)await give(name+'.jpg',await blobOf(p.canvas,'image/jpeg',.92))}
    else if(kind==='pdf'){const p=await picture(true);if(p){const j=new Uint8Array(await(await blobOf(p.canvas,'image/jpeg',.92)).arrayBuffer());await give(name+'.pdf',toPDF(j,p.canvas.width,p.canvas.height))}}
    else if(kind==='psd'){const box=regionBox();if(box){await assetsReady();const k=Math.min(2,3000/Math.max(box.x1-box.x0,box.y1-box.y0)),w=Math.round((box.x1-box.x0)*k),hh=Math.round((box.y1-box.y0)*k),base=[k,0,0,k,-box.x0*k,-box.y0*k],buf=mk(w,hh),layers=[],merged=mk(w,hh),mg=merged.getContext('2d');
        const bg=mk(w,hh),bgx=bg.getContext('2d');bgx.fillStyle=paper().bg;bgx.fillRect(0,0,w,hh);if(withPaper){layers.push({name:'Paper',op:1,on:true,blend:'source-over',canvas:bg});mg.drawImage(bg,0,0)}
        for(const l of doc.layers){const c=mk(w,hh),g=c.getContext('2d');for(const it of l.items)paintItem(g,it,base,buf);layers.push({name:l.name,op:l.op,on:l.on,blend:l.blend,canvas:c});if(l.on){mg.globalAlpha=l.op;mg.globalCompositeOperation=l.blend;mg.drawImage(c,0,0)}}
        await give(name+'.psd',toPSD(w,hh,layers,merged))}else say('Draw something first')}
    else if(kind==='svg'){const box=regionBox();if(box)await give(name+'.svg',toSVG(box));else say('Draw something first')}
    else if(kind==='dxf'){const box=regionBox();if(box)await give(name+'.dxf.txt',toDXF(box));else say('Draw something first')}
    else await give(name+'.sketch.json',JSON.stringify(Object.assign({},doc,{thumb:null})))}
  catch(e){say('Export did not finish')}busy()}
function exportPanel(d){d.append(h('h3',{},'What to send'),chips([['all','All'],['screen','Screen'],['sel','Selection'],['art','Artboard']],region,v=>{region=v;fillDrawer()}),
    toggle('Paper colour',withPaper,()=>{withPaper=!withPaper;fillDrawer()}),toggle('Grid',withGrid,()=>{withGrid=!withGrid;fillDrawer()}),h('h3',{},'As'));
  if(navigator.clipboard&&window.ClipboardItem&&!window.claude)d.append(h('button',{type:'button',class:'row-btn','data-export':'copy',on:{click:copyDrawing}},h('b',{},'Copy picture'),h('small',{},'Paste straight into WhatsApp or Claude')));
  for(const[k,t,sub]of[['png','PNG picture','For WhatsApp and chat'],['jpg','JPEG picture','Smaller file'],['pdf','PDF','One page'],['psd','PSD with layers','For Photoshop or Procreate'],['svg','SVG lines','Vector; painted brushes become plain lines'],['dxf','DXF lines','For CAD. Saves as .dxf.txt: rename to .dxf'],['json','Workspace file','Everything, to reopen here']])
    d.append(h('button',{type:'button',class:'row-btn','data-export':k,on:{click:()=>exportAs(k)}},h('b',{},t),h('small',{},sub)))}

/* ---------- the shelf of sketches ---------- */
function openDoc(d){doc=d;undoStack=[];redoStack=[];sel.clear();caches.clear();images.clear();live=null;focusLayer=null;view=d.view||{x:W/2,y:H/2,z:1,r:0};d.view=view;$('title').value=d.name;updateZoom();buildAll();render();drawOverlay();if(drawerName)fillDrawer()}
async function openGallery(){closeDrawer();await saveNow();const g=$('gallery');g.hidden=false;g.textContent='';
  let docs=[];try{docs=await tx('docs','readonly',s=>s.getAll())||[]}catch(e){}if(!docs.length)docs=[doc];docs.sort((a,b)=>b.when-a.when);
  g.append(h('div',{class:'head'},h('h2',{},'My sketches'),button('New sketch',async()=>{const d=newDoc('Sketch '+(docs.length+1));d.paper=doc.paper;g.hidden=true;openDoc(d);await saveNow()},{id:'newdoc'}),iconButton('close','Close',()=>{g.hidden=true})));
  const grid=h('div',{class:'cards'});g.append(grid);
  docs.forEach((d,n)=>{let sure=false;const del=iconButton('trash','Delete',async()=>{if(!sure){sure=true;del.classList.add('sure');del.textContent='Tap again to delete';return}await tx('docs','readwrite',s=>s.delete(d.id));if(d.id===doc.id){const rest=docs.filter(x=>x.id!==d.id);openDoc(rest[0]||newDoc());await saveNow()}openGallery()},'danger');
    const card=h('div',{class:'card'+(d.id===doc.id?' on':''),style:n<12?'--i:'+n:'--i:12'},button('',()=>{g.hidden=true;if(d.id!==doc.id){openDoc(d);save()}},{class:'open','aria-label':'Open '+d.name}),
      h('div',{class:'meta'},h('div',{},h('b',{},d.name),h('small',{},new Date(d.when).toLocaleString([], {day:'numeric',month:'short',hour:'2-digit',minute:'2-digit'}))),
      iconButton('copy','Duplicate',async()=>{const c=Object.assign(structuredClone(d),{id:newDoc().id,name:d.name+' copy',when:Date.now()});await tx('docs','readwrite',s=>s.put(c));openGallery()}),del));
    if(d.thumb)card.firstChild.append(h('img',{src:d.thumb,alt:''}));grid.append(card)})}
