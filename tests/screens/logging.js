const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
(async()=>{const m=await G({locateFile:p=>D+p});let log=null,kph=0,send=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(send&&m._sim_millis()>=next){const r=kph*10;if(log!==null)m._sim_can_rx(0x178,0,log.n,log.b,0);m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
 const cmd=s=>{const p=m.stringToNewUTF8(s);const r=m.UTF8ToString(m._sim_command(p));m._free(p);return r.trim()};
 const shot=()=>{const p=m._sim_fb();return Buffer.from(m.HEAPU8.slice(p,p+960*240*4))};
 const save=n=>png(n,shot(),960,240);
 const scr=()=>+cmd('screen').match(/screen (\d+)/)[1], on=()=>/bridge: on/.test(cmd('bridge'));
 // box: covers the odometer (y 205-230, x 80-280): dark there, border still at x 347
 const box=()=>{const f=shot();let lit=0;for(let y=208;y<232;y++)for(let x=60;x<290;x++)if(f[(y*960+x)*4]>100)lit++;return lit<200};
 const hold=ms=>{m._sim_set_buttons(16);step(ms);m._sim_set_buttons(0);step(300)};
 const ok=(n,c,x='')=>{if(!c)bad++;console.log((c?'PASS ':'FAIL ')+n,x)};


 // the red record symbol left of the odometer: [red pixels, top, bottom, right edge]
 const icon=()=>{const f=shot();let n=0,a=999,b=0,r=0;for(let y=190;y<236;y++)for(let x=20;x<80;x++){const i=(y*960+x)*4;if(f[i]>100&&f[i+1]<90){n++;a=Math.min(a,y);b=Math.max(b,y);r=Math.max(r,x)}}return [n,a,b,r]};
 const lit=()=>icon()[0]>100;
 m._sim_start();let seen=false;for(let i=0;i<160&&!seen;i++){step(50);seen=lit()}
 ok('in the icon check at start-up',seen);step(4000);ok('then off, no 0x178',!lit());
 log={n:8,b:0};step(1000);ok('off: 0x178 without the bit',!lit());
 log={n:8,b:0xBF};step(1000);ok('off: every other bit of byte 0',!lit());
 log={n:8,b:0x4000};step(1000);ok('off: the bit in byte 1',!lit());
 log={n:8,b:0x40};step(300);const q=icon();ok('on with B0 bit 6',lit());ok('next to the odometer, clear of the border and digits',q[1]>=204&&q[2]<=229&&q[3]<=56,q);save('logging.png');
 let steady=true;for(let i=0;i<50;i++){step(100);steady=steady&&lit()}ok('steady while it stays on',steady);
 cmd('screen 3');step(500);ok('on every screen',lit());
 log={n:8,b:0};step(300);const still=lit();step(500);ok('goes out within half a second or so of the bit',still&&!lit());
 log={n:1,b:0x40};step(300);ok('a 1-byte message counts too',lit());
 log=null;step(900);ok('goes out when the message stops',!lit());
 process.exit(bad)})()
