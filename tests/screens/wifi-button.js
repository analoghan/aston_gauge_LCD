const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
(async()=>{const m=await G({locateFile:p=>D+p});let kph=0,send=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(send&&m._sim_millis()>=next){const r=kph*10;m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
 const cmd=s=>{const p=m.stringToNewUTF8(s);const r=m.UTF8ToString(m._sim_command(p));m._free(p);return r.trim()};
 const shot=()=>{const p=m._sim_fb();return Buffer.from(m.HEAPU8.slice(p,p+960*240*4))};
 const save=n=>png(n,shot(),960,240);
 const scr=()=>+cmd('screen').match(/screen (\d+)/)[1], on=()=>/bridge: on/.test(cmd('bridge'));
 // box: covers the odometer (y 205-230, x 80-280): dark there, border still at x 347
 const box=()=>{const f=shot();let lit=0;for(let y=208;y<232;y++)for(let x=60;x<290;x++)if(f[(y*960+x)*4]>100)lit++;return lit<200};
 const hold=ms=>{m._sim_set_buttons(16);step(ms);m._sim_set_buttons(0);step(300)};
 const ok=(n,c,x='')=>{if(!c)bad++;console.log((c?'PASS ':'FAIL ')+n,x)};

 const icon=()=>{const f=shot();let n=0;for(let y=200;y<236;y++)for(let x=606;x<660;x++)if(f[(y*960+x)*4]>100)n++;return n};
 const line=(l,x)=>cmd('bridge').includes(l);
 if(process.argv[2])  {const p=m.stringToNewUTF8(process.argv[2]);m._sim_prefs_load(p);m._free(p)}
 m._sim_start();
 if(process.argv[2]){ const want=process.argv[3]==='1';let early=false;for(let i=0;i<60;i++){step(100);early=early||(icon()>0&&!on())}
  step(9000);ok('after a restart: '+(want?'on':'off')+', logo agrees, no box',on()===want&&(icon()>50)===want&&!box()&&!early);if(want)save('restart.png');process.exit(bad)}
 step(4500+0);let lamp=0;for(let i=0;i<80;i++){step(100);lamp=Math.max(lamp,icon())}ok('no logo during start-up while off',lamp===0,lamp);const s0=scr();
 hold(200);const s1=scr();ok('short press changes the screen',s1!==s0&&!on()&&!box());
 hold(4500);const s2=scr();ok('4.5 s hold is still only a press',s2!==s1&&!on()&&!box());
 hold(5400);ok('hold: on, box, logo, same screen',on()&&box()&&icon()>50&&scr()===s2,icon());save('on.png');
 const dump=()=>m.UTF8ToString(m._sim_prefs_dump());const onPrefs=dump();
 hold(200);ok('press puts the box away, logo stays',on()&&!box()&&icon()>50&&scr()===s2);save('logo.png');
 hold(5400);ok('hold again: off, no logo, note shown',!on()&&icon()===0&&scr()===s2&&box());save('off.png');step(3500);hold(5400);step(3500);hold(9000);ok('a longer hold still toggles only once',!on()&&icon()===0&&scr()===s2);const offPrefs=dump();
 step(3500);ok('note goes away',!box());
 hold(5400);step(115000);const a=box();step(6000);ok('box leaves after 2 minutes, stays on',a&&!box()&&on()&&icon()>50);
 step(1500000);ok('still on after 25 more minutes',on());
 hold(5400);step(3500);hold(5400);const b=box();kph=20;step(1000);ok('moving takes the password away, stays on',b&&!box()&&on());
 hold(5400);step(3500);ok('off while moving',!on()&&icon()===0);
 hold(5400);ok('on while moving',on()&&box()&&icon()>50);save('moving.png');step(3500);ok('its note goes away',!box()&&on());
 cmd('wifi off');step(300);ok('console wifi off = same switch',!on()&&icon()===0);cmd('wifi on');step(300);ok('console wifi on = same switch',on()&&icon()>50);
 const cp=require('child_process');for(const [p,w] of [[onPrefs,'1'],[offPrefs,'0']]){const r=cp.spawnSync('node',[__filename,p,w],{encoding:'utf8'});process.stdout.write(r.stdout+r.stderr);if(r.status)bad++}
 console.log(bad?bad+' FAILED':'ALL PASS');process.exit(bad?1:0)})();
