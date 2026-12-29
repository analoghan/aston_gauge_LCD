const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
(async()=>{const m=await G({locateFile:p=>D+p});let volts=126,key=0,kph=0,send=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(send&&m._sim_millis()>=next){const r=kph*10;m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);m._sim_can_rx(0x649,0,8,0,(volts<<8)>>>0);if(key>=0)m._sim_can_rx(0x17C,0,8,(key<<8)>>>0,0);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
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
 const load=s=>{const p=m.stringToNewUTF8(s);m._sim_prefs_load(p);m._free(p)};
 const [,,part,prefs,reason]=process.argv,cp=require('child_process');
 if(part==='boot'){load(prefs);m._sim_set_reset_reason(+reason);m._sim_start();if(process.argv[5]){step(+process.argv[5]);console.log('@@'+m.UTF8ToString(m._sim_prefs_dump()));process.exit(0)}step(12000);console.log(cmd('restarts'));kp(0x20,5600);save('status'+reason+'.png');step(66000);console.log('@@'+m.UTF8ToString(m._sim_prefs_dump()));process.exit(0)}


 m._sim_start();step(12000);const odo=()=>+cmd('status').match(/Odometer ([\d.]+)/)[1];
 kph=100;step(500);const a=odo(),t0=m._sim_millis();step(600000);const b=odo(),t1=m._sim_millis(),want=100/1.609344*(t1-t0)/3600000;ok('odometer: 10 min at 100 km/h',Math.abs(b-a-want)<0.02,(b-a).toFixed(2)+' of '+want.toFixed(3)+' mi');kph=0;step(1000);
 const val=k=>JSON.parse(cmd('status json')).values.find(v=>v.title===k).value;
 ok('battery',val('Battery V')===12.6,val('Battery V'));
 send=false;const f=(len,ext,v)=>{for(let i=0;i<40;i++){m._sim_can_rx(0x649,ext,len,0,(v<<8)>>>0);step(10)}};
 f(8,0,130);ok('whole frame used',val('Battery V')===13);step(700);f(4,0,90);ok('short frame ignored',val('Battery V')===null,val('Battery V'));f(8,1,90);ok('29-bit frame with the same number ignored',val('Battery V')===null);f(8,0,131);ok('and back',val('Battery V')===13.1);
 for(let i=0;i<500;i++)m._sim_can_rx(0x100,0,8,0,0);step(50);const j=JSON.parse(cmd('status json')).can;ok('status counts every missed frame',j.overflows>400&&j.overflows<500,j.overflows);
 send=true;next=m._sim_millis();step(500);
 // the layout, now in the other memory
 const def=cmd('layout show');ok('built-in layout shown',/b=cruise_set/.test(def));cmd('layout begin');
 for(const l of ['s','l b=battery','r b=map','s','l c=0x123 t="Test" p=7 n=8','+ d=1 m=0.5','r b=speed','w b=battery above=14 ms=0'])ok('add '+l,cmd('layout add '+l)==='ok');
 ok('check',cmd('layout check')==='ok: 2 screens, 1 warnings',cmd('layout check'));ok('commit',/^ok: 2/.test(cmd('layout commit')));step(500);
 ok('shown, saved',/screen \d of 2/.test(cmd('screen'))&&/Test/.test(cmd('layout show')));cmd('screen 1');step(300);for(let i=0;i<30;i++){m._sim_can_rx(0x123,0,1,50,0);step(10)}ok('its own CAN signal, 1-byte frame',val('Test')===25,val('Test'));
 const saved=m.UTF8ToString(m._sim_prefs_dump());ok('bad line refused, layout kept',cmd('layout begin')==='ok'&&cmd('layout add s')==='ok'&&/^error/.test(cmd('layout commit'))&&/of 2/.test(cmd('screen')));
 volts=145;step(600);save('alert.png');ok('warning on',JSON.parse(cmd('status json')).warnings[0].on);m._sim_set_ota(1,42,0);step(300);save('alert_ota.png');m._sim_set_ota(0,0,0);step(300);hold(200);volts=126;step(2500);
 cmd('layout reset');step(500);ok('reset',/of 9/.test(cmd('screen'))&&cmd('layout show')===def);
 const r=require('child_process').spawnSync('node',[__dirname+'/warnings-restart.js',saved],{encoding:'utf8'});process.stdout.write(r.stdout+r.stderr.slice(0,300));if(r.status)bad++;
 console.log(bad?bad+' FAILED':'ALL PASS');process.exit(bad?1:0)})();
