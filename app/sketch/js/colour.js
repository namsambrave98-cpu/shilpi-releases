'use strict';
/* The colour wheel opens out of the tool wheel, around the same centre, and spins under the pen or finger.
   Rings of colour, HSL or RGB arcs and palettes all live inside the one disc. */
const CW={open:false,mode:'wheel',angle:0,speed:0,raf:0,hsl:[212,.25,.14],from:null};
const CR=236,SPOKES=36,STEP=360/SPOKES,SHADE0=108,SHADE=15.25,GREY0=78,GREY1=104;

/* even-looking colours: equal steps of lightness around every hue */
function oklch(L,C,H){for(;;){const a=C*Math.cos(H*Math.PI/180),b=C*Math.sin(H*Math.PI/180),l=(L+.3963377774*a+.2158037573*b)**3,m=(L-.1055613458*a-.0638541728*b)**3,s=(L-.0894841775*a-1.291485548*b)**3;
    const rgb=[4.0767416621*l-3.3077115913*m+.2309699292*s,-1.2684380046*l+2.6097574011*m-.3413193965*s,-.0041960863*l-.7034186147*m+1.707614701*s];
    if(C>.001&&rgb.some(v=>v<-.002||v>1.002)){C*=.93;continue}
    return'#'+rgb.map(v=>{v=clamp(v,0,1);return Math.round(255*(v<=.0031308?12.92*v:1.055*v**(1/2.4)-.055)).toString(16).padStart(2,'0')}).join('')}}
const SHADES=[[.95,.035],[.89,.075],[.82,.12],[.74,.17],[.66,.2],[.57,.2],[.48,.165],[.38,.115]];
const HUES=Array.from({length:SPOKES},(_,i)=>SHADES.map(([L,C])=>oklch(L,C,25+i*STEP)));
/* white, neutral greys, black, warm greys, cool greys, earth tones */
const GREYS=(()=>{const run=(n,a,b,C,H)=>Array.from({length:n},(_,i)=>oklch(a+(b-a)*i/(n-1),C,H));
  return['#ffffff',...run(8,.93,.24,0,0),'#000000',...run(8,.92,.27,.018,70),...run(8,.92,.27,.025,255),...run(10,.9,.3,.075,55)]})();

function toHsl(hex){const[r,g,b]=[1,3,5].map(i=>parseInt(hex.slice(i,i+2),16)/255),mx=Math.max(r,g,b),mn=Math.min(r,g,b),d=mx-mn,l=(mx+mn)/2;let x=0;if(d)x=mx===r?((g-b)/d)%6:mx===g?(b-r)/d+2:(r-g)/d+4;return[(x*60+360)%360,d?d/(1-Math.abs(2*l-1)):0,l]}
const rgbOf=hex=>[1,3,5].map(i=>parseInt(hex.slice(i,i+2),16));
const hexOf=rgb=>'#'+rgb.map(v=>Math.round(clamp(v,0,255)).toString(16).padStart(2,'0')).join('');
const polar=(r,deg)=>[r*Math.cos((deg-90)*Math.PI/180),r*Math.sin((deg-90)*Math.PI/180)];
/* degrees run clockwise from twelve o'clock */
function ring(r0,r1,a0,a1){const[x0,y0]=polar(r1,a0),[x1,y1]=polar(r1,a1),[x2,y2]=polar(r0,a1),[x3,y3]=polar(r0,a0),big=a1-a0>180?1:0,f=v=>v.toFixed(2);
  return`M${f(x0)} ${f(y0)}A${r1} ${r1} 0 ${big} 1 ${f(x1)} ${f(y1)}L${f(x2)} ${f(y2)}A${r0} ${r0} 0 ${big} 0 ${f(x3)} ${f(y3)}Z`}
function cwSvg(cls){const s=document.createElementNS(NS,'svg');s.setAttribute('viewBox',`${-CR} ${-CR} ${CR*2} ${CR*2}`);s.setAttribute('class',cls);return s}

/* ---- where the disc and its label sit ---- */
function cwPlace(){const el=$('cwheel'),R=Math.min(CR,Math.floor((Math.min(W,H)-16)/2));
  const t=$('wheelbox').getBoundingClientRect(),folded=prefs.wheel.min,left=prefs.hand==='left';
  const from=CW.from=folded?[t.left+36,t.top+36]:[t.left+(W<=620?118:144),t.top+(W<=620?118:144)];
  const x=clamp(from[0],R+8,W-R-8),y=clamp(from[1],R+8,H-R-8);
  Object.assign(el.style,{left:x-R+'px',top:y-R+'px',width:R*2+'px',height:R*2+'px'});
  const cap=$('ccap'),ch=44,above=y-R-ch-8,below=y+R+8;
  cap.style.top=(above>=64?above:below+ch<=H-4?below:H-ch-8)+'px';
  cap.style.left=clamp(x-cap.offsetWidth/2,8,Math.max(8,W-cap.offsetWidth-8))+'px';
  return{dx:from[0]-x,dy:from[1]-y,left}}

/* ---- rings that spin ---- */
function cwTurn(){const s=$('cwheel').querySelector('.spin');if(s)s.style.transform=`rotate(${CW.angle}deg)`}
function cwDraw(){const el=$('cwheel');el.textContent='';el.append(h('div',{class:'base'}));
  const spin=h('div',{class:'spin'}),s=cwSvg('rings');spin.append(s);el.append(spin);
  if(CW.mode==='wheel'){
    for(let i=0;i<SPOKES;i++){const a=i*STEP,b=a+STEP;sv(s,'path',{d:ring(GREY0,GREY1,a,b),fill:GREYS[i],class:'cell'});HUES[i].forEach((c,j)=>sv(s,'path',{d:ring(SHADE0+j*SHADE,SHADE0+(j+1)*SHADE,a,b),fill:c,class:'cell'}))}
    sv(s,'path',{class:'mark2',d:''});sv(s,'path',{class:'mark1',d:''})}
  else if(CW.mode==='sets'){const sets=[prefs.recent,...[...prefs.palettes].reverse()].filter(a=>a.length).slice(0,4);
    sets.forEach((set,row)=>{const r=100+row*36,step=34/r*180/Math.PI,n=Math.max(1,Math.floor(360/step)),gap=360/n;
      sv(s,'circle',{cx:0,cy:0,r,class:'track'});
      for(let i=0;i<Math.min(set.length,n);i++){const[x,y]=polar(r,i*gap);sv(s,'circle',{cx:x,cy:y,r:15,fill:set[i],class:'chipdot'+(set[i]===curColour()?' on':''),'data-c':set[i]})}})}
  const hub=cwSvg('hub');el.append(hub);
  if(CW.mode==='hsl'||CW.mode==='rgb')cwArcs(hub);
  [['wheel','Wheel'],['hsl','HSL'],['rgb','RGB'],['sets','Sets'],['pick','Pick'],['ink','Ink']].forEach(([id,label],i)=>{const g=sv(hub,'g',{class:'key'+(CW.mode===id?' on':''),role:'button',tabindex:0,'aria-label':{wheel:'Colour wheel',hsl:'Hue, saturation and lightness',rgb:'Red, green and blue',sets:'Recent colours and palettes',pick:'Pick a colour from the drawing',ink:'Ink that suits the paper'}[id],'data-key':id});
    sv(g,'path',{d:ring(38,72,i*60-29,i*60+29)});const[x,y]=polar(55,i*60);sv(g,'text',{x,y:y+4,'text-anchor':'middle'},label);
    g.addEventListener('keydown',e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();cwKey(id)}})});
  const dot=sv(hub,'g',{class:'now',role:'button',tabindex:0,'aria-label':'Close the colour wheel'});sv(dot,'circle',{cx:0,cy:0,r:34,class:'ring2'});sv(dot,'circle',{cx:0,cy:0,r:33,class:'ring1'});sv(dot,'circle',{cx:0,cy:0,r:29,class:'nowfill',fill:curColour()});
  dot.addEventListener('keydown',e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();closeColour()}});
  cwTurn();cwMark()}
/* outline the colour in use */
function cwMark(){const el=$('cwheel'),c=curColour(),fillNow=el.querySelector('.nowfill');if(fillNow)fillNow.setAttribute('fill',c);
  const hex=$('chex');if(document.activeElement!==hex)hex.value=c;$('cdot').style.background=c;
  if(CW.mode!=='wheel'){el.querySelectorAll('.chipdot').forEach(d=>d.classList.toggle('on',d.dataset.c===c));return}
  let d='',g=GREYS.indexOf(c);if(g>=0)d=ring(GREY0,GREY1,g*STEP,(g+1)*STEP);
  else for(let i=0;i<SPOKES;i++){const j=HUES[i].indexOf(c);if(j>=0){d=ring(SHADE0+j*SHADE-1,SHADE0+(j+1)*SHADE+1,i*STEP-.3,(i+1)*STEP+.3);break}}
  el.querySelectorAll('.mark1,.mark2').forEach(m=>m.setAttribute('d',d))}
/* turn so the colour in use comes to the side that faces the page */
function cwFace(){const c=curColour();let a=null,g=GREYS.indexOf(c);if(g>=0)a=g*STEP+STEP/2;else HUES.forEach((r,i)=>{if(r.includes(c))a=i*STEP+STEP/2});
  if(a!=null)CW.angle=(prefs.hand==='left'?-45:45)-a}

/* ---- HSL and RGB as arcs around the hub ---- */
function cwChannels(){const c=curColour();if(CW.mode==='rgb'){const v=rgbOf(c);return[['R',v[0],255],['G',v[1],255],['B',v[2],255]]}
  return[['H',CW.hsl[0],360],['S',CW.hsl[1]*100,100],['L',CW.hsl[2]*100,100]]}
function cwWith(i,v){if(CW.mode==='rgb'){const a=rgbOf(curColour());a[i]=v;return hexOf(a)}
  const a=[...CW.hsl];a[i]=i?v/100:v;return hsl(a[0],a[1],a[2])}
const ARC0=-135,SWEEP=270,ARCR=[200,160,120];
function cwArcs(hub){const ch=cwChannels();
  ch.forEach(([name,val,max],i)=>{const r=ARCR[i],g=sv(hub,'g',{class:'arc',role:'slider',tabindex:0,'aria-label':{H:'Hue',S:'Saturation',L:'Lightness',R:'Red',G:'Green',B:'Blue'}[name],'data-i':i}),N=54;
    for(let k=0;k<N;k++)sv(g,'path',{d:ring(r-14,r+14,ARC0+k*SWEEP/N,ARC0+(k+1)*SWEEP/N+.4),class:'band'});
    sv(g,'circle',{r:17,class:'knob2'});sv(g,'circle',{r:15,class:'knob'});
    sv(hub,'text',{x:0,y:r+5,'text-anchor':'middle',class:'val','data-v':i},'');
    g.addEventListener('keydown',e=>{const k=e.key==='ArrowRight'||e.key==='ArrowUp'?1:e.key==='ArrowLeft'||e.key==='ArrowDown'?-1:0;if(k){e.preventDefault();cwSet(i,clamp(cwChannels()[i][1]+k*max/50,0,max),true)}})});
  cwPaint(hub)}
function cwPaint(hub){const ch=cwChannels(),N=54;
  ch.forEach(([name,val,max],i)=>{const g=hub.querySelector(`.arc[data-i="${i}"]`);if(!g)return;
    g.querySelectorAll('.band').forEach((p,k)=>{const v=(k+.5)/N*max,c=name==='H'?hsl(v,.85,.55):cwWith(i,v);p.setAttribute('fill',c);p.setAttribute('stroke',c)});
    const[x,y]=polar(ARCR[i],ARC0+val/max*SWEEP);g.querySelectorAll('circle').forEach(c=>{c.setAttribute('cx',x);c.setAttribute('cy',y)});g.querySelector('.knob').setAttribute('fill',curColour());
    g.setAttribute('aria-valuenow',Math.round(val));hub.querySelector(`.val[data-v="${i}"]`).textContent=name+' '+Math.round(val)+(name==='H'?'°':name==='S'||name==='L'?'%':'')})}
/* while a knob moves only the colour changes; the rest of the screen catches up on release */
function cwSet(i,v,done){const c=cwWith(i,v);if(CW.mode==='hsl')CW.hsl[i]=i?v/100:v;prefs.colour=c;const hub=$('cwheel').querySelector('.hub');cwPaint(hub);cwMark();if(done)setColour(c)}

/* ---- opening, picking, closing ---- */
function cwPick(c){setColour(c);CW.hsl=toHsl(curColour());cwMark()}
function cwKey(id){if(id==='pick'){prefs.tool='eyedrop';closeColour();buildAll();say('Tap the drawing to pick a colour');return}
  if(id==='ink'){setColour(null);CW.hsl=toHsl(curColour());if(CW.mode==='hsl'||CW.mode==='rgb')cwDraw();else cwMark();say('Ink follows the paper');return}
  if(CW.mode===id)return;CW.mode=id;CW.speed=0;CW.angle=0;if(id==='wheel')cwFace();cwDraw();cwCap();cwPlace();
  if(!calm())$('cwheel').querySelector('.spin').animate([{transform:`rotate(${CW.angle-40}deg) scale(.9)`,opacity:0},{transform:`rotate(${CW.angle}deg)`,opacity:1}],{duration:320,easing:'cubic-bezier(.2,.8,.2,1)'})}
function cwCap(){$('csave').hidden=$('cedit').hidden=CW.mode!=='sets'}
function openColour(){if(CW.open)return;CW.open=true;closePopover();$('hint').hidden=true;CW.hsl=toHsl(curColour());CW.speed=0;cwFace();
  const el=$('cwheel');el.getAnimations().forEach(a=>a.cancel());el.style.pointerEvents='';el.hidden=false;$('ccap').hidden=false;cwCap();cwDraw();const p=cwPlace();document.body.classList.add('colouring');
  if(!calm()){el.animate([{transform:`translate(${p.dx}px,${p.dy}px) scale(.6)`,opacity:0},{transform:'none',opacity:1}],{duration:340,easing:'cubic-bezier(.3,1.25,.5,1)'});
    el.querySelector('.spin').animate([{transform:`rotate(${CW.angle-70}deg)`},{transform:`rotate(${CW.angle}deg)`}],{duration:520,easing:'cubic-bezier(.2,.8,.2,1)'})}}
function closeColour(){if(!CW.open)return;CW.open=false;closePopover();CW.speed=0;cancelAnimationFrame(CW.raf);document.body.classList.remove('colouring');$('ccap').hidden=true;
  const el=$('cwheel'),done=()=>{if(!CW.open){el.hidden=true;el.textContent=''}};if(calm()){done();return}
  el.style.pointerEvents='none';
  const r=el.getBoundingClientRect(),dx=CW.from[0]-(r.left+r.width/2),dy=CW.from[1]-(r.top+r.height/2);
  el.animate([{transform:'none',opacity:1},{transform:`translate(${dx}px,${dy}px) scale(.6)`,opacity:0}],{duration:180,easing:'cubic-bezier(.4,0,1,1)',fill:'forwards'}).onfinish=()=>{el.getAnimations().forEach(a=>a.cancel());done()}}
function cwCoast(){let last=performance.now();const tick=now=>{const dt=Math.min(40,now-last);last=now;CW.angle+=CW.speed*dt;CW.speed*=Math.pow(.994,dt);cwTurn();if(Math.abs(CW.speed)>.01)CW.raf=requestAnimationFrame(tick);else CW.speed=0};CW.raf=requestAnimationFrame(tick)}

function initColour(){const el=$('cwheel');
  const at=e=>{const r=el.getBoundingClientRect(),k=CR*2/r.width,x=(e.clientX-r.left-r.width/2)*k,y=(e.clientY-r.top-r.height/2)*k;return{r:Math.hypot(x,y),a:(Math.atan2(y,x)*180/Math.PI+450)%360}};
  el.addEventListener('pointerdown',e=>{e.preventDefault();e.stopPropagation();cancelAnimationFrame(CW.raf);const caught=Math.abs(CW.speed)>.05;CW.speed=0;
    const p=at(e);try{el.setPointerCapture(e.pointerId)}catch(x){}
    const end=fn=>{const up=ev=>{el.removeEventListener('pointerup',up);el.removeEventListener('pointercancel',up);el.removeEventListener('pointermove',mv);fn&&fn(ev)};let mv=()=>{};return{up,move:m=>{mv=m;el.addEventListener('pointermove',mv)},go(){el.addEventListener('pointerup',up);el.addEventListener('pointercancel',up)}}};
    if(p.r<37){end(()=>closeColour()).go();return}
    if(p.r<74){const i=Math.floor(((p.a+30)%360)/60);end(()=>cwKey(['wheel','hsl','rgb','sets','pick','ink'][i])).go();return}
    if(CW.mode==='hsl'||CW.mode==='rgb'){const i=ARCR.findIndex(r=>Math.abs(p.r-r)<=20);if(i<0)return;const max=cwChannels()[i][2];
      const value=ev=>{let a=at(ev).a;if(a>180)a-=360;return clamp((a-ARC0)/SWEEP,0,1)*max};cwSet(i,value(e));
      const t=end(()=>setColour(prefs.colour));t.move(m=>cwSet(i,value(m)));t.go();return}
    /* drag spins, a tap picks */
    let prev=p.a,moved=0,when=performance.now(),v=0;const x0=e.clientX,y0=e.clientY;
    const t=end(()=>{if(moved){if(performance.now()-when<80&&Math.abs(v)>.04&&!calm()){CW.speed=clamp(v,-1.2,1.2);cwCoast()}return}
      if(caught)return;const q=at(e),deg=(q.a-CW.angle%360+720)%360,i=Math.floor(deg/STEP)%SPOKES;
      if(CW.mode==='wheel'){if(q.r>=GREY0&&q.r<=GREY1+2)cwPick(GREYS[i]);else if(q.r>=SHADE0-2&&q.r<=CR){cwPick(HUES[i][clamp(Math.floor((q.r-SHADE0)/SHADE),0,SHADES.length-1)])}}
      else{const k=Math.PI/180,x=q.r*Math.sin(deg*k),y=-q.r*Math.cos(deg*k),hit=[...el.querySelectorAll('.chipdot')].find(c=>Math.hypot(c.getAttribute('cx')-x,c.getAttribute('cy')-y)<19);if(hit)cwPick(hit.dataset.c)}});
    t.move(m=>{if(!moved&&Math.hypot(m.clientX-x0,m.clientY-y0)<7)return;const a=at(m).a,d=((a-prev+540)%360)-180,now=performance.now();prev=a;moved=1;CW.angle+=d;v=.6*v+.4*d/Math.max(8,now-when);when=now;cwTurn()});t.go()});
  el.addEventListener('wheel',e=>{e.preventDefault();cancelAnimationFrame(CW.raf);CW.speed=0;CW.angle+=(e.deltaY||e.deltaX)*.1;cwTurn()},{passive:false});
  el.addEventListener('keydown',e=>{if(e.key==='Escape'){e.stopPropagation();closeColour()}});
  $('cclose').innerHTML=icon('close',18);$('csave').innerHTML=icon('plus',18);
  $('cclose').addEventListener('click',closeColour);
  $('csave').addEventListener('click',()=>{if(!prefs.recent.length){say('Pick a few colours first');return}prefs.palettes.push(prefs.recent.slice(0,10));save();cwDraw();say('Saved as a palette')});
  $('cedit').addEventListener('click',()=>{const r=$('ccap').getBoundingClientRect();openPopover(palettePanel,r.left,r.top+52)});
  $('chex').addEventListener('change',e=>{let v=e.target.value.trim().toLowerCase();if(v[0]!=='#')v='#'+v;if(/^#[0-9a-f]{6}$/.test(v)){cwPick(v);if(CW.mode==='wheel'){cwFace();cwTurn()}else cwDraw()}else e.target.value=curColour()});
  $('chex').addEventListener('focus',e=>e.target.select());
  $('chex').addEventListener('keydown',e=>{e.stopPropagation();if(e.key==='Enter')e.target.blur()})}
/* palettes can be added to and removed from here */
function palettePanel(p){p.append(h('div',{class:'small'},'Your palettes'));
  prefs.palettes.forEach((pal,i)=>p.append(h('div',{class:'swrow'},pal.map(c=>h('button',{type:'button',class:'sw',style:'background:'+c,'aria-label':'Colour '+c,title:c,on:{click:()=>cwPick(c)}})),
    iconButton('plus','Add current colour to this palette',()=>{if(pal.length<10){pal.push(curColour());save();refreshPopover();cwDraw()}}),iconButton('trash','Delete palette',()=>{prefs.palettes.splice(i,1);save();refreshPopover();cwDraw()}))))}
