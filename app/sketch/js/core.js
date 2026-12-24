'use strict';
/* shared helpers, document model, storage and history */
const $=id=>document.getElementById(id);
const clamp=(v,a,b)=>Math.min(b,Math.max(a,v));
const lerp=(a,b,t)=>a+(b-a)*t;
const TAU=Math.PI*2;
const CELL=40;
function rng(seed){let s=((seed|0)*9301+49297)%2147483647;if(s<=0)s+=2147483646;return()=>(s=(s*48271)%2147483647)/2147483647}
const mk=(w,h)=>{const c=document.createElement('canvas');c.width=Math.max(1,Math.round(w));c.height=Math.max(1,Math.round(h));return c};

/* matrices are [a,b,c,d,e,f] like canvas */
const M={id:[1,0,0,1,0,0],
  mul:(m,n)=>[m[0]*n[0]+m[2]*n[1],m[1]*n[0]+m[3]*n[1],m[0]*n[2]+m[2]*n[3],m[1]*n[2]+m[3]*n[3],m[0]*n[4]+m[2]*n[5]+m[4],m[1]*n[4]+m[3]*n[5]+m[5]],
  at:(m,x,y)=>({x:m[0]*x+m[2]*y+m[4],y:m[1]*x+m[3]*y+m[5]}),
  inv(m){const d=m[0]*m[3]-m[1]*m[2];return[m[3]/d,-m[1]/d,-m[2]/d,m[0]/d,(m[2]*m[5]-m[3]*m[4])/d,(m[1]*m[4]-m[0]*m[5])/d]},
  move:(x,y)=>[1,0,0,1,x,y],
  about(cx,cy,sx,sy,rot){const c=Math.cos(rot),s=Math.sin(rot);return M.mul(M.move(cx,cy),M.mul([c,s,-s,c,0,0],M.mul([sx,0,0,sy,0,0],M.move(-cx,-cy))))},
  scaleOf:m=>Math.sqrt(Math.abs(m[0]*m[3]-m[1]*m[2]))};

const PAPERS=[{n:'White',bg:'#ffffff',grid:'#c3ccd6',ink:'#1b232c'},{n:'Cream',bg:'#f7f1e1',grid:'#d3c8a8',ink:'#2b2620'},{n:'Kraft',bg:'#c8a87e',grid:'#a98a62',ink:'#22180f'},{n:'Trace',bg:'#eef0ec',grid:'#c8cec4',ink:'#20262a'},{n:'Blueprint',bg:'#14365c',grid:'#3d6591',ink:'#eaf3ff'},{n:'Charcoal',bg:'#171a1f',grid:'#363d47',ink:'#e8ecf0'}];
const SCALES=[{l:'1 ft',v:1,u:'ft'},{l:'6 in',v:.5,u:'ft'},{l:'2 ft',v:2,u:'ft'},{l:'100 mm',v:100,u:'mm'},{l:'500 mm',v:500,u:'mm'},{l:'1 m',v:1000,u:'mm'}];

/* ---------- state ---------- */
let doc=null;
const prefs={slots:['dynamic','fixed','hb','chisel','watercolor','airbrush','eraser','slice'],slot:0,tool:null,brush:{},colour:null,recent:[],palettes:[['#1b232c','#d6453d','#f2a33a','#2f8f5b','#1f6fb8','#7a4fb5','#8a5a36','#9aa4ae']],curve:0,finger:'auto',wheel:{x:null,y:null,min:null},objects:[],theme:'auto',hand:'right'};
function newDoc(name){return{id:'d'+Date.now().toString(36)+Math.floor(Math.random()*1e4),name:name||'Untitled sketch',when:Date.now(),
  layers:[{id:1,name:'Layer 1',on:true,lock:false,op:1,blend:'source-over',items:[]}],active:1,next:2,paper:0,
  grid:{type:'dots',size:40,vps:null},snap:true,measure:true,scale:0,ratio:1,artboard:null,guide:null,sym:{mode:'off',n:6},view:null,assets:{}}}
const nid=()=>doc.next++;
const layerById=id=>doc.layers.find(l=>l.id===id);
const activeLayer=()=>layerById(doc.active)||doc.layers[doc.layers.length-1];
const paper=()=>PAPERS[doc.paper]||PAPERS[0];
const isDark=()=>doc.paper>3;

/* ---------- storage: IndexedDB with a quiet fallback ---------- */
let db=null;
function openDB(){return new Promise(res=>{try{const r=indexedDB.open('sketch-workspace',1);r.onupgradeneeded=()=>{r.result.createObjectStore('docs',{keyPath:'id'});r.result.createObjectStore('meta')};r.onsuccess=()=>res(r.result);r.onerror=()=>res(null);setTimeout(()=>res(null),3000)}catch(e){res(null)}})}
function tx(store,mode,fn){return new Promise((res,rej)=>{if(!db){res(undefined);return}const t=db.transaction(store,mode),r=fn(t.objectStore(store));t.oncomplete=()=>res(r&&r.result);t.onerror=()=>rej(t.error);t.onabort=()=>rej(t.error)})}
let saveTimer=0,dirty=false;
let thumbAt=0;
function save(){dirty=true;clearTimeout(saveTimer);saveTimer=setTimeout(()=>saveNow(false),1200)}
async function saveNow(withThumb=true){if(!doc)return;clearTimeout(saveTimer);if(!withThumb&&act){save();return}dirty=false;doc.when=Date.now();
  try{/* the small preview costs a full redraw, so it is not made after every stroke */
    if(withThumb||!doc.thumb||performance.now()-thumbAt>60000){doc.thumb=makeThumb();thumbAt=performance.now()}await tx('docs','readwrite',s=>s.put(doc));await tx('meta','readwrite',s=>{s.put(JSON.parse(JSON.stringify(prefs)),'prefs');s.put(doc.id,'last')})}
  catch(e){say('Could not keep the drawing on this device. Use Export to keep a copy.')}
  if(!db)say('This view cannot keep drawings. Use Export to save your work.')}
document.addEventListener('visibilitychange',()=>{if(document.hidden&&dirty)saveNow(true)});

/* ---------- history ---------- */
let undoStack=[],redoStack=[];
function record(undoFn,redoFn){undoStack.push({u:undoFn,r:redoFn});if(undoStack.length>150)undoStack.shift();redoStack=[];save()}
function doUndo(){const e=undoStack.pop();if(!e)return;e.u();redoStack.push(e);afterHistory()}
function doRedo(){const e=redoStack.pop();if(!e)return;e.r();undoStack.push(e);afterHistory()}
function afterHistory(){sel.clear();if(!layerById(doc.active))doc.active=doc.layers[doc.layers.length-1].id;render();refreshPanels();save()}
/* change the items of some layers as one step */
function changeItems(changes){const before=changes.map(c=>[c.layer,c.layer.items]);for(const c of changes)c.layer.items=c.items;const after=changes.map(c=>[c.layer,c.items]);
  record(()=>{for(const[l,i]of before)l.items=i},()=>{for(const[l,i]of after)l.items=i})}
function changeLayers(fn){const snap=()=>({order:doc.layers.slice(),props:doc.layers.map(l=>Object.assign({},l)),active:doc.active});
  const put=s=>{s.order.forEach((l,i)=>Object.assign(l,s.props[i]));doc.layers=s.order.slice();doc.active=s.active};
  const a=snap();fn();const b=snap();record(()=>put(a),()=>put(b))}
