const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
// The low battery notice: engine off and running, the starter, settings, a button, what comes before it
(async()=>{const m=await G({locateFile:p=>D+p});let volts=126,rpm=0,warn=0,kph=0,batt=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(m._sim_millis()>=next){const r=kph*10;m._sim_can_rx(0x640,0,8,((rpm>>8)|((rpm&255)<<8))>>>0,0);m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);m._sim_can_rx(0x64C,0,8,0,warn<<8);if(batt)m._sim_can_rx(0x649,0,8,0,(volts<<8)>>>0);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
 const cmd=s=>{const p=m.stringToNewUTF8(s);const r=m.UTF8ToString(m._sim_command(p));m._free(p);return r.trim()};
 const shot=()=>{const p=m._sim_fb();return Buffer.from(m.HEAPU8.slice(p,p+960*240*4))},save=n=>png(n,shot(),960,240);
 const scr=()=>+cmd('screen').match(/screen (\d+)/)[1],ok=(n,c,x='')=>{if(!c)bad++;console.log((c?'PASS ':'FAIL ')+n,c?'':x)};
 // the box covers the odometer (y 208-232): dark there. Its text stays inside the border
 const box=()=>{const f=shot();let lit=0;for(let y=208;y<232;y++)for(let x=60;x<290;x++)if(f[(y*960+x)*4]>100)lit++;return lit<200};
 const edge=()=>{const f=shot();let n=0;for(let y=20;y<220;y++)for(const x of [6,7,8,9,338,339,340,341])if(f[(y*960+x)*4]>100)n++;return n};
 const press=()=>{m._sim_set_buttons(16);step(100);m._sim_set_buttons(0);step(200)};
 m._sim_start();step(15000);
 ok('12.6 V, engine off: nothing',!box());
 volts=117;step(8000);ok('low for 8 s: not yet',!box());step(3000);ok('low for 11 s: notice',box()&&edge()===0,edge());save('batt_off.png');
 const s=scr();press();ok('a button puts it away, same screen',!box()&&scr()===s);
 step(280000);ok('quiet for a while',!box());step(20000);ok('back after 5 min',box());step(16000);ok('goes by itself',!box());
 volts=119;step(400000);ok('11.9 V: nothing',!box());
 volts=95;rpm=200;step(6000);rpm=900;volts=124;step(15000);ok('starter, then not charging yet: nothing',!box());
 volts=142;step(60000);ok('charging: nothing',!box());
 volts=125;step(11500);ok('running at 12.5 V: notice',box()&&edge()===0,edge());save('batt_run.png');
 volts=142;step(500);ok('charging again: gone at once',!box());
 cmd('set batt_run_low 0');step(400000);volts=120;step(20000);ok('0 = never',!box());cmd('reset batt_run_low');
 volts=142;step(400000);volts=120;warn=8;step(20000);const b=box();warn=0;step(1500);ok('waits for an ECU warning to end',!b&&box(),b);
 m._sim_set_ota(1,42,0);step(300);m._sim_set_ota(0,0,0);step(300);ok('an update takes its place',!box());
 volts=142;step(400000);batt=false;rpm=0;step(20000);ok('no voltage: nothing',!box());
 console.log(bad?'FAILED':'ALL PASS');process.exit(bad)})();
