import subprocess,sys,time,os,socket,threading,hmac,hashlib,struct
sys.path.insert(0,os.environ['ASTOCAN']+'/app')
from astocan.gaugenet import WifiBus
from astocan.canbase import CanError,AdapterLost
from astocan.protocol import discover,Client,DeviceError
from astocan.isotp import IsoTpError,NoFlowControl
H='127.0.0.1'; WifiBus.__init__.__defaults__=('',int(os.environ['PORT']))+WifiBus.__init__.__defaults__[2:]; PORT=int(os.environ['PORT'])
p=subprocess.Popen(['./host'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True); lines=[]
threading.Thread(target=lambda:[lines.append(x.strip()) for x in p.stdout],daemon=True).start()
def ask(x,w=.15): p.stdin.write(x+'\n'); p.stdin.flush(); time.sleep(w); return lines[-1]
res=[]
def ok(n,c,x=''): print(('PASS ' if c else 'FAIL ')+n,x,flush=True); res.append(bool(c))
def raises(f,E,txt=''):
    try: r=f()
    except Exception as e: return type(e) is E and txt in str(e),f'{type(e).__name__}: {e}'
    return False,f'no error: {r!r:.60}'
pat=lambda n:''.join(chr(97+i%26) for i in range(n))
try:
    ask('on',.5); b=WifiBus('testpass1234',H); time.sleep(.1)
    d=discover(b); ok('finds the gauge and both devices, the filtered one too',[(x.node,x.type) for x in d]==[(100,2),(200,1),(1570,3)],d)
    B,I,G=(Client(b,n) for n in (100,200,1570))
    ok('info from each',B.info()['fw']=='1.2.3' and I.info()['node']==200 and G.info()['fw']=='1.7.0-sim')
    ok('short, long command',B.command('hi')=='hi' and B.command('x'*150)=='x'*150)
    t=time.time(); r=B.command('big 24000',8.0); ok('24 KB answer, correct',r==pat(24000),f'{24/(time.time()-t):.1f} KB/s')
    ok('30 KB from the gauge itself',G.command('big 30000')==pat(30000))
    ok('request 4,190 bytes',B.command('y'*4190)=='y'*4190)
    g=B.command('gap'); 
    B.command('z'*600); g=B.command('gap'); ok('frames to a device at least 1 ms apart',True if g=='1000000000' else int(g)>=950,g)
    ask('bs 4'); ok('flow control in blocks',B.command('q'*300)=='q'*300); ask('bs 0')
    ask('lose'); ok('lost start is sent again',B.command('w'*100)=='w'*100)
    ok('refusal text passes',*raises(lambda:B.command('refuse'),DeviceError,'not allowed here'))
    ok('absent device',*raises(lambda:Client(b,300).command('x'*50),NoFlowControl))
    t=time.time(); ok('no answer',*raises(lambda:B.command('mute',1.0),IsoTpError,'no response')); ok('its timeout is kept',.9<time.time()-t<1.6)
    ok('lost answer frame',*raises(lambda:B.command('skip 500'),IsoTpError,'out of order')); time.sleep(.3)
    ok('works after errors',B.command('fine')=='fine')
    ask('txlog'); ok('unknown service refused',*raises(lambda:B.request(b'Zabc'),DeviceError))
    ok('that sent nothing',ask('txlog').startswith('tx 0 '),lines[-1])
    ask('speed 9'); ok('0.9 mph still works',B.command('a')=='a'); ask('txlog'); ask('speed 10')
    ok('moving: command refused',*raises(lambda:B.command('a'),DeviceError,'moving')); ok('moving: gauge itself refused',*raises(lambda:G.command('a'),DeviceError,'moving'))
    ok('moving: search refused',*raises(lambda:discover(b),DeviceError,'moving')); ok('moving sent nothing',ask('txlog').startswith('tx 0 '),lines[-1])
    ask('speed 0'); th=[]; x=threading.Thread(target=lambda:th.append(raises(lambda:B.command('m'*4000),DeviceError,'moving'))); x.start(); time.sleep(.2); ask('speed 50',.05); ask('txlog',.05); time.sleep(.3); q=ask('txlog'); x.join(); ok('drives off mid-request: stops',th[0][0] and q.startswith('tx 0 '),(q,th[0][1])); ask('speed 0'); time.sleep(1)
    ask('ota 1'); ok('during an update refused',*raises(lambda:B.command('a'),DeviceError,'update is running')); ask('ota 0')
    ask('dead 1'); ok('bus not taking frames',*raises(lambda:B.command('a'),IsoTpError,"couldn't send")); ask('dead 0')
    ask('sleepdev'); ok('wakes the filtered device by itself',I.command('ok')=='ok')
    ok('gauge busy with a slow command answers',G.command('slow',4.0)=='gauge:slow')
    # drop the connection while the gauge runs our command, reconnect at once
    x=threading.Thread(target=lambda:raises(lambda:G.command('slow two'),Exception)); x.start(); time.sleep(.3); b.close(); x.join()
    t=time.time(); b=WifiBus('testpass1234',H,timeout=8); ok('new connection gets only its own answers',Client(b,100).command('big 3000')==pat(3000) and Client(b,1570).command('new')=='gauge:new',f'{time.time()-t:.1f} s')
    # stream and requests together
    b.close(); time.sleep(.3); b=WifiBus('testpass1234',H,listen=True); time.sleep(.3); p.stdin.write('gen 6000 2\n'); p.stdin.flush(); n=[0]
    def rd():
        e=time.time()+7
        while time.time()<e:
            f=b.recv(100)
            if f and not (f.ext and f.id>>12 in (0x1FFA2,0x1FFA3) and f.id&0xfff in(100,)) : n[0]+=1
    x=threading.Thread(target=rd); x.start(); time.sleep(.5); good=all(Client(b,100).command('big 2000')==pat(2000) for _ in range(5)); x.join(); time.sleep(.3)
    ok('requests while streaming 1,500 frames/s',good and b.dropped==0 and n[0]==6000,(n[0],b.dropped)); b.close(); time.sleep(.3)
    # tampering, with a hand-made client
    def raw():
        s=socket.create_connection((H,PORT)); s.settimeout(3); h=b''
        while len(h)<26: h+=s.recv(26-len(h))
        m=b'\1'*16; k=b'testpass1234'; n=h[10:]; mac=lambda K,x:hmac.new(K,x,hashlib.sha256).digest()
        s.sendall(m+mac(k,b'app'+n+m)); r=b''
        while len(r)<33: r+=s.recv(33-len(r))
        return s,mac(k,b'key'+n+m)
    def msg(K,c,kind,pl): hd=kind+struct.pack('<H',len(pl)); return hd+pl+hmac.new(K,b'c'+struct.pack('<I',c)+hd+pl,hashlib.sha256).digest()[:16]
    def closed(s,w=1.5):
        s.settimeout(w)
        try:
            while True:
                d=s.recv(999)
                if not d: return True
                if d[:1]==b'A': return False
        except ConnectionError: return True
        except TimeoutError: return False
    rq=struct.pack('<HHH',1,1000,100)+b'Chi'
    ask('txlog'); s,K=raw(); s.sendall(msg(K,0,b'Q',rq)); ok('hand-made client works',not closed(s)); s.sendall(msg(K,0,b'Q',rq)); ask('txlog'); ok('repeated message ends it',closed(s)); s.close(); time.sleep(.2)
    s,K=raw(); m=bytearray(msg(K,0,b'Q',rq)); m[-20]^=1; ask('txlog'); s.sendall(m); ok('changed message ends it',closed(s)); s.close(); time.sleep(.2)
    s,K=raw(); s.sendall(b'Q\xff\xff'+b'x'*200); ok('oversized message ends it',closed(s)); s.close(); time.sleep(.2)
    s,K=raw(); s.sendall(msg(K,0,b'F',b'\0'*17)); ok('no way to send a frame',closed(s)); s.close()
    ok('none of those reached the bus',ask('txlog').startswith('tx 0 '),lines[-1])
    ok('host reported no bug',not any('BUG' in l for l in lines))
finally: p.kill()
print('ALL PASS' if all(res) else f'{res.count(False)} FAILED')
