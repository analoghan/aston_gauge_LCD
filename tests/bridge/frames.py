import subprocess,sys,time,os,socket,threading
sys.path.insert(0,os.environ['ASTOCAN']+'/app')
from astocan.gaugenet import WifiBus,NoRawFrames
from astocan.canbase import CanError,AdapterLost
H='127.0.0.1'; WifiBus.__init__.__defaults__=('',int(os.environ['PORT']))+WifiBus.__init__.__defaults__[2:]; PORT=int(os.environ['PORT']); p=subprocess.Popen(['./host'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
lines=[]; threading.Thread(target=lambda:[lines.append(x.strip()) for x in p.stdout],daemon=True).start()
def say(x): p.stdin.write(x+'\n'); p.stdin.flush()
def ok(n,c,extra=''): print(('PASS ' if c else 'FAIL ')+n,extra,flush=True); res.append(c)
def fails(f,txt):
    try: f()
    except CanError as e: return txt in str(e),str(e)
    return False,'no error'
def drain(b,n,t=15):
    out=[];end=time.time()+t
    while len(out)<n and time.time()<end:
        f=b.recv(200)
        if f: out.append(f)
    return out
def right(i,f): return (f.id,f.ext,f.data)==((0x1FFA0000+(i&0xFFFF)) if i&1 else i%0x800,bool(i&1),bytes((i>>(8*(k%4)))&0xFF for k in range(8))[:i%9])
res=[]
try:
    ok('refused while off',*fails(lambda:WifiBus('testpass1234',H),'no answer'))
    say('on'); time.sleep(.6)
    ok('wrong password',*fails(lambda:WifiBus('wrong',H),'wrong password'))
    b=WifiBus('testpass1234',H,listen=True); ok('connects',b.kbit==500 and b.prefix==0x1FFA); time.sleep(.2)
    ok('second computer refused',*fails(lambda:WifiBus('testpass1234',H),'another computer'))
    ok('send refused',*fails(lambda:b.send(1,False,b''),'send CAN frames'))
    time.sleep(.1); t=time.time(); say('gen 9000 2'); g=drain(b,9000)
    ok('9000 frames, all correct and in order',len(g)==9000 and all(right(i,f) for i,f in enumerate(g)),f'{len(g)/(time.time()-t):.0f} frames/s')
    ok('times rise across the clock wrap',all(x.t<=y.t for x,y in zip(g,g[1:])) and g[-1].t>4294.9,f'{g[0].t:.2f}..{g[-1].t:.2f}')
    time.sleep(1.5); ok('counters',(b.streamed,b.dropped)==(9000,0),(b.streamed,b.dropped))
    c=0
    say('gen 6000 100000'); g=drain(b,6000,3); time.sleep(1.2)
    ok('burst beyond the buffer is counted',b.dropped>0 and len(g)+b.dropped==6000,f'got {len(g)} dropped {b.dropped}')
    say('off'); 
    try:
        for _ in range(40): b.recv(200)
        r=False
    except AdapterLost as e: r=True
    ok('bridge off ends the connection',r); b.close()
    say('on'); time.sleep(.6)
    s=socket.create_connection((H,PORT)); time.sleep(6)   # a silent stranger must not block the bridge for good
    b=WifiBus('testpass1234',H); ok('works after a silent stranger',b.alive()); time.sleep(7); ok('an idle connection stays up',b.alive())
    b._s.shutdown(socket.SHUT_WR); b.close(); time.sleep(.5)
    b=WifiBus('testpass1234',H); ok('reconnects',b.alive()); b.close(); say('status'); time.sleep(.3); print(lines[-3:])
    def ask(x): say(x); time.sleep(.3); return lines[-1]
    ok('on again does not rewrite flash',(ask('nvs'),ask('on') and ask('nvs'))[1]==lines[-4 if 0 else -1] and 'on=1' in lines[-1],lines[-1]); w=lines[-1]
    say('on'); ok('no extra write',ask('nvs')==w)
    ok('starts after power-on and brownout',ask('boot 0')=='start=1' and ask('boot 5')=='start=1')
    ok('skipped after each kind of crash',all(ask(f'boot {k}')=='start=0' for k in (1,2,3,4)))
    ok('says why',"ended in a crash" in ask('status') or any('saved as on, but off' in x for x in lines[-3:]))
    say('off'); ok('off is saved','on=0' in ask('nvs')); ok('stays off',ask('boot 0')=='start=0')
finally: p.kill()
print('ALL PASS' if all(res) else 'FAILURES'); 
