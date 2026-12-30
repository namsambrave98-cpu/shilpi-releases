'use strict';
/* Inside Design Studio: a frozen view of the model arrives as a new sketch to draw over. */
async function hostView(m){try{
  const img=new Image();img.src=m.png;await img.decode();
  await saveNow(true);
  const d=newDoc(m.name||'View');d.paper=doc.paper;d.layers=[];
  openDoc(Object.assign(d,{layers:[{id:1,name:'View',on:true,lock:true,op:1,blend:'source-over',items:[]},{id:2,name:'Notes',on:true,lock:false,op:1,blend:'source-over',items:[]}],active:2,next:3}));
  const c=mk(img.naturalWidth,img.naturalHeight);c.getContext('2d').drawImage(img,0,0);
  const src=placeImage(c,null,'image'),f=Math.min(1,W*.8/c.width,H*.8/c.height),mid=toWorld(W/2,H/2);
  doc.layers[0].items.push({id:nid(),t:'img',src,w:c.width,h:c.height,m:[f,0,0,f,mid.x-c.width*f/2,mid.y-c.height*f/2],op:1});
  setColour('#d8352a');   // red ink shows on a light or a dark view
  $('hint').hidden=true;render();refreshPanels();await saveNow(true);say('The view is locked underneath. Draw on top of it.')}
  catch(e){say('That view could not be opened')}}
if(window.chrome&&window.chrome.webview){
  window.chrome.webview.addEventListener('message',e=>{if(!e.data)return;if(e.data.type==='view')hostView(e.data);else if(e.data.type==='ai')aiAsked(e.data,t=>window.chrome.webview.postMessage(t))});
  const ready=()=>document.body.classList.contains('ready')?window.chrome.webview.postMessage('ready'):setTimeout(ready,50);ready()}
