const zlib=require('zlib'),fs=require('fs'),D=process.env.SIM+'/';
const G=require(D+'gaugesim.js');
function png(name,rgba,w,h){const T=[];for(let n=0;n<256;n++){let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;T[n]=c>>>0}
 const crc=b=>{let c=0xFFFFFFFF;for(const x of b)c=T[(c^x)&255]^(c>>>8);return(c^0xFFFFFFFF)>>>0};
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]),l=Buffer.alloc(4),e=Buffer.alloc(4);l.writeUInt32BE(d.length);e.writeUInt32BE(crc(b));return Buffer.concat([l,b,e])};
 const hd=Buffer.alloc(13);hd.writeUInt32BE(w,0);hd.writeUInt32BE(h,4);hd[8]=8;hd[9]=6;const raw=Buffer.alloc(h*(w*4+1));
 for(let y=0;y<h;y++)rgba.copy(raw,y*(w*4+1)+1,y*w*4,(y+1)*w*4);
 fs.writeFileSync(name,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',hd),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]))}
(async()=>{const m=await G({locateFile:p=>D+p});let l1=100,l2=100,warn=0,volts=126,key=0,kph=0,send=true,next=0,bad=0;
 const step=ms=>{for(let i=0;i<ms;i+=10){if(send&&m._sim_millis()>=next){const r=kph*10;m._sim_can_rx(0x659,0,8,0,((r>>8)|((r&255)<<8))>>>0);if(l1)m._sim_can_rx(0x651,0,8,(l1<<16|(l2||0)<<24)>>>0,0);m._sim_can_rx(0x64C,0,8,0,warn<<8);m._sim_can_rx(0x649,0,8,0,(volts<<8)>>>0);if(key>=0)m._sim_can_rx(0x17C,0,8,(key<<8)>>>0,0);next=m._sim_millis()+50}m._sim_set_advance(10);m._sim_advance()}};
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

 const px=x0=>{const f=shot();let n=0;for(let y=20;y<220;y++)for(let x=x0+10;x<x0+338;x++){const i=(y*960+x)*4;if(f[i]>120&&f[i+1]>120)n++}return n};
 const edge=x0=>{const f=shot();let n=0;for(let y=20;y<220;y++)for(const x of [x0+4,x0+5,x0+342,x0+343]){const i=(y*960+x)*4;if(f[i]>120)n++}return n};
 const next5=()=>{m._sim_set_buttons(16);step(5300);m._sim_set_buttons(0);step(400)};
 m._sim_start();step(12000);
 ok('wifi off',/^Wi-Fi off\nUses its own network\. Home network: none/.test(cmd('wifi')),cmd('wifi'));ok('no test page commands',/^wifi \[json/.test(cmd('wifi redraw on'))&&/^wifi \[json/.test(cmd('wifi rate 5')));
 let r=cmd('wifi home "Garage Wi-Fi" "correct horse"');ok('saved',/home network saved, using it/.test(r)&&!/horse/.test(r),r);
 next5();save('h_box.png');ok('box on the left',px(0)>400&&edge(0)===0,[px(0),edge(0)]);
 let j=JSON.parse(cmd('wifi json'));ok('json',j.state==='on'&&j.atHome&&j.home==='Garage Wi-Fi'&&j.ip==='192.168.1.50',j);
 m._sim_set_buttons(64);step(5300);m._sim_set_buttons(0);step(1500);save('h_status.png');ok('status fits',edge(582)===0&&edge(0)===0,[edge(0),edge(582)]);m._sim_set_buttons(64);step(200);m._sim_set_buttons(0);step(500);
 cmd('wifi home "A very long network name indeed" "correct horse"');m._sim_set_buttons(64);step(5300);m._sim_set_buttons(0);step(1500);save('h_long.png');ok('a long name fits',edge(582)===0);m._sim_set_buttons(64);step(200);m._sim_set_buttons(0);step(500);
 next5();ok('off',/^Wi-Fi off/.test(cmd('wifi')));cmd('wifi home "Away" "correct horse"');next5();save('h_away.png');ok('away: box fits',edge(0)===0&&px(0)>400);j=JSON.parse(cmd('wifi json'));ok('away json',!j.atHome&&j.use==='home'&&j.why==='not found',j);
 cmd('wifi own');ok('own',JSON.parse(cmd('wifi json')).use==='own');cmd('wifi forget');ok('forgotten',JSON.parse(cmd('wifi json')).home==='');
 j=JSON.parse((cmd('wifi home "q\\"b\\\\s" "12345678"'),cmd('wifi json')));ok('quotes and backslashes',j.home==='q"b\\s',j.home);
 const st=cmd('restarts');ok('restarts still fine',/Restarts, newest/.test(st));
 console.log(bad?bad+' FAILED':'ALL PASS');process.exit(bad?1:0)})();
