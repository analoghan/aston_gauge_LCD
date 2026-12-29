const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
// The bars under the numbers: zones, marker, peak and lowest ticks, boost from zero, knock by cylinder, the layout's bar=
(async()=>{const m=await G({locateFile:p=>D+p});let bad=0,next=0,key=0,warn=0,stop49=false,rpm=900;
 const v={ect:128,oil:3100,map:300,kn:[0,0,0,0,0,0,0,0]};   // 190 F, 45 PSI, 30 kPa absolute
 const step=ms=>{for(let i=0;i<ms;i+=10){if(m._sim_millis()>=next){const lo=b=>((b[0]|b[1]<<8|b[2]<<16|b[3]<<24)>>>0),tx=(id,b)=>m._sim_can_rx(id,0,8,lo(b),lo(b.slice(4)));
   tx(0x640,[rpm>>8,rpm&255,v.map>>8,v.map&255,0,250,0,0]);if(!stop49)tx(0x649,[v.ect,v.ect,60,0,0,142,0,0]);tx(0x644,[0,0,0,0,0,0,v.oil>>8,v.oil&255]);tx(0x64B,v.kn);tx(0x64C,[0,0,0,0,0,warn,0,0]);tx(0x17C,[0,key,0,0,0,0,0,0]);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
 const cmd=s=>{const p=m.stringToNewUTF8(s);const r=m.UTF8ToString(m._sim_command(p));m._free(p);return r.trim()};
 const shot=()=>{const p=m._sim_fb();return Buffer.from(m.HEAPU8.slice(p,p+960*240*4))},save=n=>png(n,shot(),960,240);
 const ok=(n,c,x='')=>{if(!c)bad++;console.log((c?'PASS ':'FAIL ')+n,c?'':JSON.stringify(x))};
 const X=[30,612];let f;const at=(k,x,y)=>{const i=((122+y)*960+X[k]+x)*4;return [f[i],f[i+1],f[i+2]]};
 const is={W:c=>Math.min(...c)>240,R:c=>c[0]>240&&c[1]<20&&c[2]<20,r:c=>c[0]>120&&c[0]<160&&c[1]<20,b:c=>c[2]>100&&c[0]<20,g:c=>Math.abs(c[0]-74)<9&&Math.abs(c[1]-74)<9,G:c=>c[1]>90&&c[1]<120&&c[0]<20,v:c=>c[2]>150&&c[0]<140&&c[0]>100,t:c=>Math.abs(c[0]-160)<9&&Math.abs(c[1]-160)<9,d:c=>Math.max(...c)<60};
 const cols=(k,y,t)=>{f=shot();const r=[];for(let x=0;x<289;x++)if(is[t](at(k,x,y)))r.push(x);return r};    // columns of that color in a row of the bar
 const mid=a=>a.length?(a[0]+a[a.length-1])/2:-1,near=(a,b,d=2)=>Math.abs(a-b)<=d,pos=(q,lo,hi)=>(q-lo)/(hi-lo)*288;
 const go=n=>{cmd('screen '+n);step(600)};
 const press=ms=>{key=0x40;step(ms);key=0;step(2600)};
 m._sim_start();step(26000);go(0);
 ok('coolant: marker at 190 on 60-260',near(mid(cols(0,9,'W')),pos(190.4,60,260)),cols(0,9,'W'));
 let z=cols(0,28,'b');ok('blue up to 100',near(z[0],0)&&near(z.at(-1),pos(100,60,260)),[z[0],z.at(-1)]);z=cols(0,28,'r');ok('red from 210',near(z[0],pos(210,60,260))&&z.at(-1)===288,[z[0],z.at(-1)]);
 ok('oil: marker at 45 on 0-100',near(mid(cols(1,9,'W')),pos(44.96,0,100)),cols(1,9,'W'));z=cols(1,28,'r');ok('oil: red below 20',z[0]===0&&near(z.at(-1),pos(20,0,100)),z.at(-1));
 v.oil=1700;step(500);v.oil=4100;step(500);ok('oil: tick at the lowest, engine running',near(mid(cols(1,11,'t')),pos(24.66,0,100)),cols(1,11,'t'));
 rpm=0;v.oil=0;step(1500);const lt=mid(cols(1,11,'t'));rpm=900;v.oil=4100;step(1000);ok('stopping the engine is not a lowest',near(lt,pos(24.66,0,100))&&near(mid(cols(1,11,'t')),lt,0),lt);
 v.ect=148;step(500);v.ect=135;step(500);ok('coolant: tick at the peak',near(mid(cols(0,11,'t')),pos(226.4,60,260)),cols(0,11,'t'));save('bar_range.png');
 key=0x40;step(800);ok('peak recall: marker at the peak',near(mid(cols(0,9,'W')),pos(226.4,60,260)),cols(0,9,'W'));key=0;step(2600);
 key=0x40;step(3500);key=0;step(2600);const m0=mid(cols(0,9,'W'));ok('peaks cleared: tick under the marker, lowest starts over',near(m0,pos(203,60,260))&&!cols(0,11,'t').some(x=>Math.abs(x-m0)>5)&&!cols(1,11,'t').some(x=>Math.abs(x-pos(24.66,0,100))<4),m0);
 v.ect=20;step(500);ok('off the scale: at the end',cols(0,9,'W')[0]===0,cols(0,9,'W'));stop49=true;step(1000);ok('no data: no marker, zones stay',!cols(0,9,'W').length&&cols(0,28,'r').length>50);stop49=false;v.ect=128;step(500);
 warn=8;step(400);ok('ECU warning: bar gone',!cols(0,28,'b').length);save('bar_warn.png');warn=0;step(1500);ok('and back',cols(0,28,'b').length>40);
 go(2);const zero=pos(0,-15,20);z=cols(0,28,'v');ok('vacuum fills left of zero',near(z[0],pos(-10.34,-15,20))&&near(z.at(-1),zero,3),[z[0],z.at(-1)]);save('bar_vac.png');ok('zero line',near(mid(cols(0,11,'W')),zero),cols(0,11,'W'));ok('no peak below zero',!cols(0,11,'R').length);
 v.map=1840;step(400);v.map=1600;step(400);z=cols(0,28,'W');ok('boost fills right of zero',near(z[0],zero)&&near(z.at(-1),pos(8.51,-15,20)),[z[0],z.at(-1)]);ok('boost peak',near(mid(cols(0,11,'R')),pos(11.99,-15,20)),cols(0,11,'R'));save('bar_boost.png');
 ok('speed: none',!cols(1,28,'g').length&&cols(1,28,'d').length===289);
 go(7);v.kn=[0,4,0,0,0,0,31,0];step(400);f=shot();const cx=i=>i*35+(i>3?16:0)+14,H=i=>{let n=0;for(let y=0;y<74;y++)if(is.W(at(1,cx(i),y))||is.R(at(1,cx(i),y)))n++;return n};
 ok('knock: cylinder 7 red, 2 white, right heights',is.R(at(1,cx(6),60))&&is.W(at(1,cx(1),71))&&near(H(6),45,2)&&near(H(1),6,2),[H(6),H(1)]);ok('the others: a grey stub',[0,2,3,4,5,7].every(i=>H(i)===0&&at(1,cx(i),72)[0]>60),[0,2,3,4,5,7].map(H));save('bar_knock.png');
 let gaps=0;for(let x=1;x<289;x++)if(!is.d(at(1,x,72))&&is.d(at(1,x-1,72)))gaps++;ok('8 bars',gaps===7,gaps+1);
 v.kn=[0,0,0,0,0,0,0,0];step(400);f=shot();ok('none now',H(6)===0);key=0x40;step(500);f=shot();ok('peak recall: each cylinder’s most',near(H(6),45,2)&&near(H(1),6,2),[H(6),H(1)]);key=0;step(2600);
 key=0x40;step(3500);key=0;step(2600);key=0x40;step(500);f=shot();ok('cleared',H(6)===0&&H(1)===0);key=0;step(2600);
 const lay=(t,n=0)=>{cmd('layout begin');for(const l of t.split('\n'))cmd('layout add '+l);const r=cmd('layout commit');step(1500);if(/^ok/.test(r))go(n);return r};
 ok('bar=off, graph instead',/^ok/.test(lay('s\nl b=ect bar=off\nr b=oil_psi graph=0:100'))&&!cols(0,28,'g').length&&!cols(1,28,'g').length);
 ok('graph=off leaves the bar',/^ok/.test(lay('s\nl b=ect graph=off\nr b=ect m=0.5555556 k=-17.77778 t="ECT C"'))&&cols(0,28,'b').length>40&&near(mid(cols(1,9,'W')),mid(cols(0,9,'W'))),[mid(cols(1,9,'W')),mid(cols(0,9,'W'))]);
 ok('AFR as a bar: green inside',/^ok/.test(lay('s\nl b=afr1 bar=10:18\nr b=battery bar=10:16'))&&cols(0,28,'G').length>120&&cols(0,28,'r').length>120);z=cols(1,28,'W');ok('no limits: fills from the left',z[0]===0&&near(z.at(-1),pos(14.2,10,16)),z.at(-1));save('bar_own.png');
 ok('mistakes refused',/not both/.test(lay('s\nl b=ect bar=0:5 graph=0:5\nr b=ect'))&&/bar= is/.test(lay('s\nl b=ect bar=5:1\nr b=ect'))&&/graph= is/.test(lay('s\nl b=ect graph=x\nr b=ect')));
 console.log(bad?'FAILED':'ALL PASS');process.exit(bad?1:0)})();
