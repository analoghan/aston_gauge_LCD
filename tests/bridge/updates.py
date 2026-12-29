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

from astocan.flow import full_update,switch_slot
from astocan.protocol import update
def img(tag,v,n): x=os.urandom(n//2)+tag+v+b':'; return x+os.urandom(n-len(x))
GT,BT,IT=b'ASTONGAUGE-FW:AstonGauge:',b'ASTONBCM-FW:AstonCANBCM:',b'CANISO-FW:CanIsolatorC6:'
try:
    ask('on',.5); b=WifiBus('testpass1234',H); D={d.node:d for d in discover(b)}; L=[]
    def up(n,im,**k): L.clear(); return full_update(b,D[n],im,0x1FFA,0x7FE,L.append,**k)
    n=400000; t=time.time(); i=up(100,img(BT,b'2.0.0',n)); ok('BCM: sent, restarted, confirmed',i['fw']=='2.0.0' and not i['pendingConfirm'],L)
    sp=[x for x in L if 'sent and checked' in x][0]; ok('no block sent again','again' not in sp,sp)
    u=int(ask('umin').split()[1]); ok('blocks 0.5 ms apart, never closer',480<=u<900,u)
    i=up(200,img(IT,b'3.0.0',60000)); ok('CANisolator, behind its filter',i['fw']=='3.0.0')
    ask('drop'); i=up(100,img(BT,b'2.1.0',40000)); ok('a lost answer: carries on',i['fw']=='2.1.0' and '1 block' in ' '.join(L),L[1])
    ok('wrong file refused',*raises(lambda:up(100,img(IT,b'9.9.9',9000)),DeviceError,'not Aston CAN BCM firmware'))
    i=switch_slot(b,D[100],0x1FFA,0x7FE,L.append); ok('BCM switched back',i['fw']=='2.0.0')
    ok('old gauge firmware refused',*raises(lambda:up(1570,img(GT,b'1.6.0-dev1',9000)),DeviceError,"can't be confirmed over")); ok('switch to old gauge firmware refused',*raises(lambda:switch_slot(b,D[1570],0x1FFA,0x7FE,print),DeviceError,"can't be confirmed over"))
    ask('txlog'); ask('gdown 7000'); t=time.time(); i=up(1570,img(GT,b'1.8.0',300000)); q=ask('txlog'); ok('gauge itself: Wi-Fi away 7 s, back, confirmed',i['fw']=='1.8.0' and not i['pendingConfirm'],(f'{time.time()-t:.0f} s',L)); ok('its image stayed off the bus',int(q.split()[1])<30,q)
    ask('gdown 1000'); b.own=None; i=up(1570,img(GT,b'1.9.0',50000)); ok('again, after a reconnect without a scan, short outage',i['fw']=='1.9.0')
    i=up(1570,img(GT,b'1.9.1',30000),confirm=False); ok('test only: left on trial, 5 minutes',i['pendingConfirm'] and i['probation']==300)
    # half an update of the gauge, then others
    G=Client(b,1570); G.request(b'Ub'+struct.pack('>I',9000)+b'\0'*32); ok('during it: other requests refused',*raises(lambda:Client(b,100).command('x'),DeviceError,'update is running'))
    b.reopen(); r=Client(b,1570).request(b'Ud'+struct.pack('>II',0,__import__('zlib').crc32(b'abc'))+b'abc'); ok('its next step after a reconnect',b'"ok":1' in r,r); Client(b,1570).abort(); ok('then free again',Client(b,100).command('x')=='x')
    ask('ota 1'); ok("someone else's update: ours refused",*raises(lambda:Client(b,1570).request(b'Ub'+struct.pack('>I',9000)+b'\0'*32),DeviceError,'update is running')); ask('ota 0')
    ask('speed 20'); ok('moving: refused',*raises(lambda:up(100,img(BT,b'3',9000)),DeviceError,'moving')); ask('speed 0')
    x=threading.Thread(target=lambda:(time.sleep(1.2),ask('speed 20'))); x.start(); ok('drives off during one: stops',*raises(lambda:up(100,img(BT,b'4.0.0',200000)),DeviceError,'moving')); x.join(); ask('speed 0'); ok('device kept its firmware',Client(b,100).info()['fw']=='2.0.0')
    ok('frames all allowed',' bad 0 ' in ask('txlog'),lines[-1]); ok('host reported no bug',not any('BUG' in l for l in lines))
finally: p.kill()
print('ALL PASS' if all(res) else f'{res.count(False)} FAILED')
