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
 m._sim_start();step(12000);const s0=scr();
 kp(0x20,200);const s1=scr();ok('keypad Prev: press changes the screen',s1!==s0&&!R());kp(0x10,200);ok('keypad Next: back',scr()===s0&&!R());
 kp(0x20,4500);ok('4.5 s Prev is still a press',scr()===s1&&!R());kp(0x10,200);
 kp(0x20,5600);ok('hold Prev: status on both gauges, same screen',L()&&R()&&scr()===s0);save('status_off.png');
 kp(0x20,5600);ok('Prev puts it away, holding on does not bring it back',!L()&&!R()&&scr()===s0);
 kp(0x20,5600);kp(0x10,200);ok('Next puts it away, same screen',!R()&&scr()===s0);
 kp(0x10,5600);ok('keypad hold Next: Wi-Fi on, box, same screen',on()&&L()&&!R()&&scr()===s0);
 kp(0x20,5600);step(1200);ok('Prev closes the Wi-Fi box and its hold opens the status',L()&&R()&&scr()===s0);save('status_on.png');
 kph=20;step(1500);save('status_moving.png');ok('stays while moving (no password)',R());kph=0;step(500);
 kp(0x10,5600);ok('keypad hold Next again: Wi-Fi off',!on()&&!R()&&scr()===s0);step(3500);
 kp(0x10,9000);ok('a longer hold toggles once',on());kp(0x10,5600);step(3500);
 key=0x10;step(2000);key=-1;step(6000);ok('keypad gone quiet mid-hold: nothing',!on());key=0;step(500);
 const t0=cmd('status');p7(200);const t1=cmd('status');p7(200);
 p7(5600);ok('gauge Trip switch held: status, same trip',L()&&R());save('status_trip.png');
 step(115000);const a=R();step(6000);ok('leaves after 2 minutes',a&&!R());
 kp(0x20,5600);m._sim_set_ota(1,10,0);step(300);const g=cmd('restarts');m._sim_set_ota(0,0,0);step(500);ok('an update takes the screen',!R());
 volts=118;step(1000);volts=125;step(66000);const d=m.UTF8ToString(m._sim_prefs_dump());
 const boot=(pr,r,ms='')=>{const o=cp.spawnSync('node',[__filename,'boot',pr,r,ms],{encoding:'utf8',maxBuffer:1e8});if(o.status)console.log(o.stderr.slice(0,500));return o.stdout.split('@@')};
 let [o1,d1]=boot(d,'9');console.log(o1);ok('brownout with the notes from flash',/brownout, power off\s+\d+ min\s+12\.5 V\s+11\.8 V\s+0\s+off\s+(\S+)/.exec(o1)?.[1]===cmd('version').match(/\d+\.\d+\.\d+\S*/)[0]);
 let [o2]=boot(d1,'4');console.log(o2);ok('two entries kept, crash first',/CRASH/.test(o2.split('\n')[2])&&/brownout/.test(o2.split('\n')[3]));
 const [,d35]=boot(d,'9','35000'),[o4]=boot(d35,'1');ok('35 s run then power off: seconds shown',/power on\s+[23]\d s /.test(o4.split('\n')[2]),o4.split('\n')[2]);const [,d5]=boot(d,'9','5000'),[o5]=boot(d5,'9');ok('5 s run: <10 s',/<10 s/.test(o5.split('\n')[2]),o5.split('\n')[2]);
 console.log(bad?bad+' FAILED':'ALL PASS');process.exit(bad?1:0)})();
