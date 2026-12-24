'use strict';
/* every brush is data: vector brushes fill an outline, stamp brushes press a tip along the line */
const BASE={tip:'hard',size:10,op:1,flow:1,sm:30,space:.12,pSize:0,pFlow:0,tSize:0,tFlow:0,speed:0,taper:0,angle:'none',rot:0,round:1,scatter:0,count:1,jSize:0,jAlpha:0,blend:'source-over',dash:0};
const BRUSHES={};
function def(cat,id,name,o){BRUSHES[id]=Object.assign({},BASE,o,{id,name,cat,vector:!!o.vector})}
def('Pens','dynamic','Dynamic pen',{vector:true,size:6,pSize:1,sm:30});
def('Pens','fixed','Fixed width',{vector:true,size:2.5,sm:35});
def('Pens','fountain','Fountain pen',{vector:true,size:7,speed:.7,pSize:.4,taper:12});
def('Pens','brushpen','Brush pen',{vector:true,size:16,pSize:1.4,taper:45,sm:40});
def('Pens','ball','Ballpoint',{vector:true,size:1.6,pSize:.25,op:.85,sm:15});
def('Pens','calli','Calligraphy',{tip:'hard',size:16,round:.16,angle:'fixed',rot:-45,space:.035,sm:35});
def('Pens','wire','Wire',{vector:true,size:1.2,screen:true,sm:40});
def('Pens','dashed','Dashed line',{vector:true,size:2.5,dash:4,sm:45});
def('Pens','dotted','Dotted line',{tip:'hard',size:4,space:2.4,sm:45});
def('Pencils','hard','Hard pencil',{tip:'grain',size:3,flow:.55,space:.18,pFlow:.8,tSize:1.2,jAlpha:.3,angle:'random'});
def('Pencils','hb','Sketch pencil',{tip:'grain',size:6,flow:.6,space:.12,pFlow:.9,pSize:.3,tSize:2.5,tFlow:.4,angle:'random'});
def('Pencils','soft','Soft pencil 6B',{tip:'grain',size:14,flow:.55,space:.1,pFlow:1,pSize:.6,tSize:3,tFlow:.5,angle:'random'});
def('Pencils','colpencil','Colour pencil',{tip:'speck',size:10,flow:.7,space:.14,pFlow:.7,tSize:2,angle:'random'});
def('Pencils','charcoal','Charcoal',{tip:'rough',size:24,flow:.5,space:.12,pFlow:.8,pSize:.5,tSize:2,angle:'random',jSize:.15});
def('Pencils','crayon','Crayon',{tip:'rough',size:18,flow:.85,space:.16,pFlow:.4,angle:'random'});
def('Pencils','chalk','Pastel chalk',{tip:'speck',size:30,flow:.75,space:.14,pFlow:.6,tSize:1.5,angle:'random'});
def('Markers','chisel','Chisel marker',{tip:'square',size:20,round:.35,angle:'azimuth',rot:-55,space:.05,op:.55,blend:'multiply'});
def('Markers','roundm','Round marker',{vector:true,size:12,op:.7,blend:'multiply'});
def('Markers','highlight','Highlighter',{tip:'square',size:28,round:.3,angle:'fixed',rot:90,space:.04,op:.35,blend:'multiply'});
def('Markers','felt','Felt tip',{tip:'medium',size:8,space:.08,pFlow:.2,op:.9});
def('Paint','round','Round brush',{tip:'medium',size:24,space:.07,flow:.7,pSize:.8,pFlow:.4,taper:20});
def('Paint','flat','Flat brush',{tip:'bristle',size:34,round:.45,angle:'dir',rot:90,space:.05,flow:.8,pSize:.3});
def('Paint','dry','Dry brush',{tip:'dry',size:36,angle:'dir',space:.06,flow:.75,pFlow:.6});
def('Paint','oil','Oil brush',{tip:'bristle',size:30,angle:'dir',space:.04,flow:.9,pSize:.5,jAlpha:.2});
def('Paint','watercolor','Watercolour',{tip:'wet',size:50,space:.045,flow:.075,op:.75,pSize:.6,pFlow:.6,jSize:.1,angle:'random',blend:'multiply'});
def('Paint','gouache','Gouache',{tip:'rough',size:30,space:.05,flow:.95,pSize:.5,angle:'dir'});
def('Paint','airbrush','Airbrush',{tip:'soft',size:60,space:.08,flow:.14,pFlow:1});
def('Paint','airfine','Fine airbrush',{tip:'soft',size:20,space:.08,flow:.25,pFlow:.8,pSize:.5});
def('Effects','spray','Spray',{tip:'spray',size:45,space:.18,flow:.7,pFlow:.6,angle:'random'});
def('Effects','splat','Splatter',{tip:'hard',size:7,space:1.3,scatter:4,count:4,jSize:.9,jAlpha:.4});
def('Effects','stipple','Stipple',{tip:'hard',size:2.5,space:1,scatter:5,count:5,pFlow:.6});
def('Effects','foliage','Foliage',{tip:'leaf',size:26,space:.45,scatter:1,count:3,jSize:.6,angle:'random',flow:.75,jAlpha:.3});
def('Effects','hatch','Hatching',{tip:'hatch',size:34,space:.25,angle:'fixed',flow:.8,pFlow:.4});
def('Effects','gravel','Gravel',{tip:'gravel',size:34,space:.6,angle:'random',jSize:.3});
def('Effects','glow','Glow',{tip:'soft',size:34,space:.07,flow:.2,blend:'lighter',pSize:.6});
def('Erasers','eraser','Hard eraser',{tip:'hard',size:24,space:.08,erase:true,sm:0});
def('Erasers','softeraser','Soft eraser',{tip:'soft',size:50,space:.08,flow:.35,erase:true,sm:0,pFlow:.8});
def('Erasers','slice','Slice eraser',{vector:true,size:20,erase:true,slice:true,sm:0});
/* tools that are not brushes but sit in the wheel like one */
for(const[id,name]of[['select','Select'],['pick','Item picker'],['nudge','Nudge'],['line','Line'],['box','Rectangle'],['ellipse','Ellipse'],['dim','Measure'],['fill','Area fill'],['bucket','Bucket'],['text','Text'],['eyedrop','Eyedropper'],['pan','Pan']])
  def('Tools',id,name,{tool:true,vector:true,size:id==='nudge'?40:id==='text'?10:2,op:id==='fill'||id==='bucket'?.5:1,sm:0});

function brushOf(id){return Object.assign({},BRUSHES[id]||BRUSHES.dynamic,prefs.brush[id])}

/* ---------- tips ---------- */
const tips=new Map(),tinted=new Map();
function tip(name){let c=tips.get(name);if(c)return c;const S=128;c=mk(S,S);const g=c.getContext('2d'),r=rng(name.length*131+name.charCodeAt(0)),h=S/2;g.fillStyle='#000';
  const disc=(x,y,rad,a=1)=>{g.globalAlpha=a;g.beginPath();g.arc(x,y,rad,0,TAU);g.fill();g.globalAlpha=1};
  const radial=stops=>{const gr=g.createRadialGradient(h,h,0,h,h,h);for(const[o,a]of stops)gr.addColorStop(o,'rgba(0,0,0,'+a+')');g.fillStyle=gr;g.fillRect(0,0,S,S);g.fillStyle='#000'};
  if(name==='hard')disc(h,h,h-1);
  else if(name==='medium')radial([[0,1],[.75,.95],[1,0]]);
  else if(name==='soft')radial([[0,.9],[.35,.55],[.7,.15],[1,0]]);
  else if(name==='wet')radial([[0,.55],[.7,.6],[.86,1],[1,0]]);
  else if(name==='square')g.fillRect(2,2,S-4,S-4);
  else if(name==='grain'){for(let i=0;i<900;i++){const a=r()*TAU,d=Math.sqrt(r())*(h-3);disc(h+Math.cos(a)*d,h+Math.sin(a)*d,1+r()*2.6,.35+r()*.65)}}
  else if(name==='speck'){for(let i=0;i<420;i++){const a=r()*TAU,d=Math.sqrt(r())*(h-4);disc(h+Math.cos(a)*d,h+Math.sin(a)*d,1.5+r()*3.5,.5+r()*.5)}}
  else if(name==='rough'){disc(h,h,h*.72,.8);for(let i=0;i<260;i++){const a=r()*TAU,d=h*.6+r()*h*.34;disc(h+Math.cos(a)*d,h+Math.sin(a)*d,1+r()*5,r())}g.globalCompositeOperation='destination-out';for(let i=0;i<380;i++)disc(r()*S,r()*S,1+r()*3,.9);g.globalCompositeOperation='source-over'}
  else if(name==='bristle'){for(let i=0;i<150;i++){const a=r()*TAU,d=Math.sqrt(r())*(h-6);disc(h+Math.cos(a)*d,h+Math.sin(a)*d,2+r()*4,.4+r()*.6)}}
  else if(name==='dry'){for(let i=0;i<26;i++){const y=6+r()*(S-12);disc(h+(r()-.5)*20,y,1.5+r()*3,.5+r()*.5)}}
  else if(name==='spray'){for(let i=0;i<170;i++){const a=r()*TAU,d=r()*(h-3);disc(h+Math.cos(a)*d,h+Math.sin(a)*d,.8+r()*1.4,.5+r()*.5)}}
  else if(name==='leaf'){g.beginPath();g.moveTo(6,h);g.quadraticCurveTo(h,14,S-6,h);g.quadraticCurveTo(h,S-14,6,h);g.fill()}
  else if(name==='hatch'){g.strokeStyle='#000';g.lineWidth=5;g.lineCap='round';for(let x=-60;x<=60;x+=24){g.beginPath();g.moveTo(h+x-22,h+40);g.lineTo(h+x+22,h-40);g.stroke()}}
  else if(name==='gravel'){g.strokeStyle='#000';g.lineWidth=4;for(let i=0;i<7;i++){const x=16+r()*96,y=16+r()*96,s=6+r()*12;g.beginPath();for(let k=0;k<6;k++){const a=k/6*TAU,d=s*(.6+r()*.6);k?g.lineTo(x+Math.cos(a)*d,y+Math.sin(a)*d):g.moveTo(x+Math.cos(a)*d,y+Math.sin(a)*d)}g.closePath();g.stroke()}}
  tips.set(name,c);return c}
function tintTip(name,colour){const k=name+colour;let c=tinted.get(k);if(c)return c;const src=tip(name);c=mk(128,128);const g=c.getContext('2d');g.drawImage(src,0,0);g.globalCompositeOperation='source-in';g.fillStyle=colour;g.fillRect(0,0,128,128);
  if(tinted.size>160)tinted.clear();tinted.set(k,c);return c}

/* ---------- pressing a line onto a canvas, a piece at a time ---------- */
class Stamper{
  constructor(g,base,item,total){this.g=g;this.base=base;this.it=item;this.b=Object.assign({},BRUSHES[item.b]||BRUSHES.dynamic,item.o);this.total=total;this.r=rng(item.id);this.path=null;this.last=null;this.len=0;this.next=0;this.zoom=M.scaleOf(base);
    this.colour=item.c||paper().ink;this.size=this.b.screen?item.size/(this.zoom/(window.devicePixelRatio||1)):item.size}
  width(p){const b=this.b;let w=this.size;
    if(b.pSize)w*=Math.max(.08,1+b.pSize*((p.p-.5)*1.5));
    if(b.speed)w*=clamp(1.25-(p.v||0)*b.speed*.5,.35,1.25);
    if(b.tSize)w*=1+(p.t||0)*b.tSize;
    if(b.taper){const L=b.taper*Math.max(1,this.size/8),a=Math.min(1,.25+p.s/L*.75);w*=a;if(this.total!=null)w*=Math.min(1,.2+(this.total-p.s)/L*.8)}
    return Math.max(.3,w)}
  add(q){if(!this.last){const p=Object.assign({s:0},q);this.last=p;if(this.b.vector)this.cap(p);else this.dab(p,0);return}
    const a=this.last,d=Math.hypot(q.x-a.x,q.y-a.y);if(!d)return;const b=Object.assign({},q,{s:a.s+d});
    if(this.b.vector)this.segment(a,b);else{const step=Math.max(this.b.space*this.width(b),.7/this.zoom),dir=Math.atan2(b.y-a.y,b.x-a.x);
      if(!this.next)this.next=step;
      while(this.next<=b.s){const f=(this.next-a.s)/d;this.dab({x:lerp(a.x,b.x,f),y:lerp(a.y,b.y,f),p:lerp(a.p,b.p,f),t:lerp(a.t||0,b.t||0,f),a:b.a,v:b.v,s:this.next},dir);this.next+=step}}
    this.last=b}
  world(){const m=this.base;this.g.setTransform(m[0],m[1],m[2],m[3],m[4],m[5])}
  cap(p){if(this.path){this.path.arc(p.x,p.y,this.width(p)/2,0,TAU);return}this.world();const g=this.g;g.fillStyle=this.colour;g.beginPath();g.arc(p.x,p.y,this.width(p)/2,0,TAU);g.fill()}
  flush(){if(!this.path)return;this.world();this.g.fillStyle=this.colour;this.g.fill(this.path)}
  segment(a,b){const g=this.g,r1=this.width(a)/2,r2=this.width(b)/2,dx=b.x-a.x,dy=b.y-a.y,l=Math.hypot(dx,dy),ux=-dy/l,uy=dx/l;
    if(this.b.dash){const unit=this.size*this.b.dash;if(Math.floor(a.s/unit)%2)return}
    /* one fill for the joint and the run, so soft edges do not stack into beads */
    const q=this.path||g;if(!this.path){this.world();g.fillStyle=this.colour;g.beginPath()}
    q.moveTo(a.x-ux*r1,a.y-uy*r1);q.lineTo(b.x-ux*r2,b.y-uy*r2);q.lineTo(b.x+ux*r2,b.y+uy*r2);q.lineTo(a.x+ux*r1,a.y+uy*r1);q.closePath();q.moveTo(b.x+r2,b.y);q.arc(b.x,b.y,r2,0,TAU);if(!this.path)g.fill()}
  dab(p,dir){const b=this.b,r=this.r,g=this.g,img=tintTip(b.tip,b.erase?'#000000':this.colour);let w=this.width(p);
    let flow=b.flow;if(b.pFlow)flow*=clamp(1+b.pFlow*((p.p-.55)*1.7),.05,1.4);if(b.tFlow)flow*=1-(p.t||0)*b.tFlow;
    for(let i=0;i<b.count;i++){let x=p.x,y=p.y;if(b.scatter){const a=r()*TAU,d=r()*b.scatter*w/2*(b.count>1?1:.6);x+=Math.cos(a)*d;y+=Math.sin(a)*d}
      const s=w*(1-r()*b.jSize),rad=b.rot*Math.PI/180;
      const ang=b.angle==='dir'?dir+rad:b.angle==='random'?r()*TAU:b.angle==='azimuth'?(p.t>.12&&p.a!=null?p.a+Math.PI/2:rad):rad;
      const c=Math.cos(ang),sn=Math.sin(ang),kx=s/128,ky=s*b.round/128,m=this.base,
        la=c*kx,lb=sn*kx,lc=-sn*ky,ld=c*ky,le=x-(la+lc)*64,lf=y-(lb+ld)*64;
      g.globalAlpha=clamp(flow*(1-r()*b.jAlpha),0,1);
      g.setTransform(m[0]*la+m[2]*lb,m[1]*la+m[3]*lb,m[0]*lc+m[2]*ld,m[1]*lc+m[3]*ld,m[0]*le+m[2]*lf+m[4],m[1]*le+m[3]*lf+m[5]);
      g.drawImage(img,0,0)}
    g.globalAlpha=1}
}
