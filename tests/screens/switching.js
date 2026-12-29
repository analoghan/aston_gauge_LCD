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

 m._sim_start();step(12000);
 const reg=()=>{const f=shot();const c=require('crypto').createHash('md5');for(let y=105;y<160;y++)c.update(f.subarray((y*960+700)*4,(y*960+900)*4));return c.digest('hex').slice(0,6)};
 const go=n=>{cmd('screen '+n);step(600)};
 go(4);const settled=reg();save('batt.png');const seen=[];
 for(let t=0;t<12;t++){go(3);step(t*10);m._sim_set_buttons(16);let tr=[],last='';for(let i=0;i<40;i++){step(10);const r=reg();if(r!==last){tr.push(i*10+'ms:'+r);last=r}if(r==='3ca62a')save('flash.png')}m._sim_set_buttons(0);step(300);seen.push(tr.join(' '))}
 const n=seen.filter(x=>x.split(' ').length>2).length;ok('no "0" on a new screen, 12 times',n===0,n+' '+seen[1]);process.exit(bad)})();
