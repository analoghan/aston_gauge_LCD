import subprocess,sys,time,os,json,urllib.request,urllib.error,threading,shutil
W=os.getcwd(); HOME=W+'/home'; shutil.rmtree(HOME,ignore_errors=True)
SD=HOME+'/Library/Application Support/AstoCAN Config'; os.makedirs(SD); SF=SD+'/settings.json'
json.dump({"connection":"wifi","wifiHost":"127.0.0.1"},open(SF,'w'))
g=subprocess.Popen(['./host'],stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,text=True)
def say(x): g.stdin.write(x+'\n'); g.stdin.flush(); time.sleep(.2)
app=os.environ['ASTOCAN']+'/app'
run="""
import sys; sys.path.insert(0,%r)
from astocan import serve,canbase
class NoBus:
    def __init__(s,*a,**k): raise canbase.CanError('test: no Kvaser')
serve.Bus=NoBus
serve.serve(port=8765)"""%app
env=dict(os.environ,HOME=HOME,PYTHONDONTWRITEBYTECODE='1')
s=subprocess.Popen([sys.executable,'-c',run],env=env,stdout=open('serve.log','w'),stderr=subprocess.STDOUT)
U='http://127.0.0.1:8765'
def api(p,body=None):
    r=urllib.request.Request(U+p,data=None if body is None else (body if isinstance(body,bytes) else json.dumps(body).encode()))
    try:
        with urllib.request.urlopen(r,timeout=25) as x: d=x.read(); return x.status,(json.loads(d) if d[:1]==b'{' else d)
    except urllib.error.HTTPError as e:
        t=e.read()
        try: return e.code,json.loads(t)
        except ValueError: return e.code,t[:200]
bad=0
def ok(n,c,x=''):
    global bad; bad+=not c; print(('PASS ' if c else 'FAIL ')+n,x,flush=True)
try:
    time.sleep(1.2); say('on')
    c,j=api('/api/state'); ok('no password yet: says so',j['connection']=='wifi' and not j['adapter'] and not j['wifiPasswordSet'],j)
    c,j=api('/api/connection',{"connection":"wifi","password":"nope"}); ok('wrong password',c==503 and 'wrong password' in j['error'],j)
    c,j=api('/api/connection',{"connection":"wifi","password":"testpass1234"}); ok('connects',c==200,j)
    c,j=api('/api/state'); ok('state',j['adapter'] and 'testpass' not in json.dumps(j),j)
    c,j=api('/api/scan'); ok('scan',[d['node'] for d in j['devices']]==[100,200,1570] and all('info' in d for d in j['devices']))
    c,j=api('/gauge/1570/api/cmd',b'c=hello'); ok('command to the gauge',c==200 and b'gauge:hello' in j,(c,j))
    img=os.urandom(90000)+b'ASTONBCM-FW:AstonCANBCM:2.0.0:'+os.urandom(20000)
    c,j=api('/api/update?node=100',img); t=time.time(); k={'running':True}
    while k['running'] and time.time()-t<40: time.sleep(.3); k=api('/api/job')[1]
    ok('update from the page',c==200 and k['ok'] and k['info']['fw']=='2.0.0',k['log']+[k['error']])
    c,j=api('/api/update?node=1570',os.urandom(30000)+b'ASTONGAUGE-FW:AstonGauge:1.5.0:'); time.sleep(1.5); k=api('/api/job')[1]; ok('gauge firmware without this connection refused',not k['ok'] and 'Kvaser' in k['error'],k['error'])
    c,j=api('/api/bitrate?kbit=250',b''); ok('bus speed refused',c==502,j); c,j=api('/api/detect',b''); ok('detect refused',c==502,j)
    say('speed 300'); c,j=api('/api/scan'); ok('moving: scan says why',c==502 and 'moving' in j['error'],j); say('speed 0')
    ok('settings file private',oct(os.stat(SF).st_mode)[-3:]=='600' and json.load(open(SF))['wifiPassword']=='testpass1234')
    if len(sys.argv)>1: shot=subprocess.run([sys.argv[1],'--headless=new','--disable-gpu','--user-data-dir='+HOME+'/chrome','--window-size=1320,640','--virtual-time-budget=6000','--screenshot='+W+'/home.png',U+'/'],capture_output=True,timeout=40)
    say('off'); time.sleep(6); c,j=api('/api/state'); ok('Wi-Fi off is noticed',not j['adapter'],j)
    if len(sys.argv)>1: subprocess.run([sys.argv[1],'--headless=new','--disable-gpu','--user-data-dir='+HOME+'/chrome','--window-size=1320,640','--virtual-time-budget=6000','--screenshot='+W+'/off.png',U+'/'],capture_output=True,timeout=40)
    say('on'); t=time.time(); up=False
    while time.time()-t<12 and not up: up=api('/api/state')[1]['adapter']; time.sleep(.5)
    ok('comes back by itself',up,f'{time.time()-t:.1f} s')
    c,j=api('/api/connection',{"connection":"kvaser"}); ok('switch to Kvaser tries the Kvaser',c==503 and 'no Kvaser' in j['error'] and json.load(open(SF))['connection']=='kvaser',j)
    c,j=api('/api/connection',{"connection":"wifi"}); ok('and back, password remembered',c==200)
    c,j=api('/api/connection',b'junk'); ok('junk refused',c==400); time.sleep(.5); s.terminate(); s.wait(5)
    r=lambda *a:subprocess.run([sys.executable,'-m','astocan',*a,'--wifi','--wifi-host','127.0.0.1'],cwd=app,env=env,capture_output=True,text=True,timeout=20)
    time.sleep(.5); x=r('scan'); ok('command line scan',x.stdout.count('node')==3,x.stdout+x.stderr); x=r('cmd','100','hello'); ok('command line cmd',x.stdout=='hello',x.stderr)
    print(open('serve.log').read()[-600:])
finally: s.kill(); g.kill()
print('ALL PASS' if not bad else f'{bad} FAILED')
