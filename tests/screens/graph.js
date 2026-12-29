const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
(async()=>{const m=await G({locateFile:p=>D+p});let spike=0,l1=100,l2=100,warn=0,volts=126,key=0,kph=0,send=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(send&&m._sim_millis()>=next){const r=kph*10;m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);if(l1&&!spike)m._sim_can_rx(0x651,0,8,(l1<<16|(l2||0)<<24)>>>0,0);m._sim_can_rx(0x64C,0,8,0,warn<<8);m._sim_can_rx(0x649,0,8,0,(volts<<8)>>>0);if(key>=0)m._sim_can_rx(0x17C,0,8,(key<<8)>>>0,0);next=m._sim_millis()+20}m._sim_set_advance(10);m._sim_advance()}};
 const cmd=s=>{const p=m.stringToNewUTF8(s);const r=m.UTF8ToString(m._sim_command(p));m._free(p);return r.trim()};
 const shot=()=>{const p=m._sim_fb();return Buffer.from(m.HEAPU8.slice(p,p+960*240*4))};
 const save=n=>png(n,shot(),960,240);
 const scr=()=>+cmd('screen').match(/screen (\d+)/)[1], on=()=>/bridge: on/.test(cmd('bridge'));
 // box: covers the odometer (y 205-230, x 80-280): dark there, border still at x 347
 const box=()=>{const f=shot();let lit=0;for(let y=208;y<232;y++)for(let x=60;x<290;x++)if(f[(y*960+x)*4]>100)lit++;return lit<200};
 const hold=ms=>{m._sim_set_buttons(16);step(ms);m._sim_set_buttons(0);step(300)};
 const ok=(n,c,x='')=>{if(!c)bad++;console.log((c?'PASS ':'FAIL ')+n,x)};


 const lit=x0=>{const f=shot();let n=0;for(let y=58;y<80;y++)for(let x=x0+110;x<x0+235;x++)if(f[(y*960+x)*4]>100)n++;return n>60};  // text between a gauge's title and value
 const L=()=>lit(0),R=()=>lit(582),kp=(k,ms)=>{key=k;step(ms);key=0;step(400)},p7=ms=>{m._sim_set_buttons(64);step(ms);m._sim_set_buttons(0);step(400)};

 const at=(f,x,y)=>[...f.subarray((y*960+x)*4,(y*960+x)*4+3)],Gn=c=>c[1]>120&&c[0]<90,Rd=c=>c[0]>120&&c[1]<60;
 const span=(x0,test)=>{const f=shot(),o=[];for(let x=x0;x<x0+289;x++){let a=null;for(let y=122;y<196;y++)if(test(at(f,x,y)))a=a===null?[y,y]:[a[0],y];o.push(a)}return o};
 const text=(y0,y1,x0)=>{const f=shot();let n=0;for(let y=y0;y<y1;y++)for(let x=x0;x<x0+200;x++)if(Math.max(...at(f,x,y))>120)n++;return n};
 const yOf=v=>122+1+(18-v)/8*72;
 m._sim_start();step(12000);cmd('screen 4');step(6000);ok('no graph on another screen',text(122,196,30)<1500&&text(68,105,100)===0);
 cmd('screen 1');let first=0;while(scr()!==1&&first<30){step(10);first++}step(20);let g=span(30,Gn);const have=g.filter(Boolean).length;ok('history was recorded while not shown',have===289,have);
 ok('number moved up',text(68,118,100)>100);const mid=g[150];ok('14.7 is at its place',Math.abs((mid[0]+mid[1])/2+.5-yOf(14.7))<=1.5,mid+' want '+yOf(14.7).toFixed(1));
 const f0=shot();ok('grey lines at 12 and 16',[12,16].every(v=>{const c=at(f0,100,Math.floor(yOf(v)));return c[0]>70&&c[0]<110&&Math.abs(c[0]-c[1])<12}));
 l1=84;l2=83;step(5000);m._sim_can_rx(0x651,0,8,(115<<16|83<<24)>>>0,0);step(10);m._sim_can_rx(0x651,0,8,(84<<16|83<<24)>>>0,0);step(3000);
 g=span(30,Rd);let sp=g.map((a,i)=>a?i:-1).filter(i=>i>=0);const top=Math.min(...g.filter(Boolean).map(a=>a[0]));ok('10 ms lean spike shows, red, full height, 3 s back',sp.length>=1&&sp.length<8&&Math.abs(top-yOf(16.9))<=2&&Math.abs(sp[0]-(288-3000/104*3))<8,[sp,top,yOf(16.9)]);ok('not on bank 2',!span(612,Rd).some(Boolean));save('g_spike.png');
 const w=span(30,Gn),drop=w.findIndex(a=>a&&a[0]>yOf(13));ok('8 s ago it was still 14.7',drop>30&&drop<80,drop);
 l1=116;step(2000);const red=span(30,Rd);ok('lean now: the end of the line is red',red.slice(235,289).every(Boolean));save('g_lean.png');
 l1=0;step(1500);l1=100;l2=100;step(1500);g=span(30,c=>Gn(c)||Rd(c));let gap=0;for(const a of g)if(!a)gap++;ok('no data: a gap, about 1 s',gap>20&&gap<60,gap);save('g_gap.png');
 warn=8;step(300);ok('ECU warning: graph gone, text there',!span(30,Gn).some(Boolean)&&text(160,196,80)>100);save('g_warn.png');warn=0;step(300);{const n=span(30,c=>Gn(c)||Rd(c)).filter(Boolean).length;ok('and back, only the gap missing',289-n===gap,[n,gap])};
 l1=220;step(11000);g=span(30,Rd);ok('off the scale: at the top edge, inside',g.every(a=>a&&a[0]>=122&&a[1]<=125),g[100]);l1=100;
 cmd('screen 4');step(300);ok('another screen: number back down, no graph',text(68,105,100)===0);cmd('screen 1');step(200);
 for(const l of ['begin','add s','add l b=afr1 graph=off','add r b=battery graph=11:15 col=below:12','add s','add l b=ect m=0.5556 k=-17.8 graph=0:120','add r b=afr2 m=0.068'])cmd('layout '+l);
 ok('layout with graphs',/^ok: 2/.test(cmd('layout commit')),cmd('layout check'));cmd('screen 0');step(6000);ok('graph=off: nothing beside the number, which is back down',!span(30,Gn).slice(0,75).some(Boolean)&&text(68,105,100)===0);
 const W=c=>Math.min(...c)>150;g=span(612,W);ok('battery graph, white, 12.6 V on 11-15',Math.abs(g[250][0]+.5-(123+(15-12.6)/4*72))<=2,g[250]);save('g_batt.png');cmd('screen 1');step(1000);save('g_units.png');g=span(612,Gn);ok('AFR in lambda keeps its place',g[280]&&Math.abs((g[280][0]+g[280][1])/2+.5-yOf(14.7))<=2,g[280]);
 cmd('layout begin');cmd('layout add s');for(const b of ['5','9:3','a:b','1:nan','0:inf']){cmd('layout begin');cmd('layout add s');cmd('layout add l b=ect graph='+b);cmd('layout add r b=map');ok('graph='+b+' refused',/graph= is/.test(cmd('layout check')))}
 console.log(bad?bad+' FAILED':'ALL PASS');process.exit(bad?1:0)})();
