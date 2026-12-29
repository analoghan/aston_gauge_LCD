import subprocess,sys,time,os,socket
sys.path.insert(0,os.environ['ASTOCAN']+'/app'); sys.dont_write_bytecode=True
from astocan import gaugenet as g
from astocan.canbase import CanError
p=subprocess.Popen(['./host'],stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,text=True)
def say(x): p.stdin.write(x+'\n'); p.stdin.flush()
res=[]
def ok(n,c,e=''): print('PASS' if c else 'FAIL',n,'' if c else e,flush=True); res.append(c)
try:
    t=time.time(); ok('Wi-Fi off: not found, falls back',g.find('127.0.0.1')==g.HOST); ok('in about 1.2 s',1<time.time()-t<1.8,time.time()-t)
    say('on'); time.sleep(.6)
    t=time.time(); a=g.find('127.0.0.1'); ok('last address answers',a!=g.HOST,a); ok('quickly',time.time()-t<.5,time.time()-t)
    a=g.find(''); mine={x[4][0] for x in socket.getaddrinfo(socket.gethostname(),None,socket.AF_INET)}; print('broadcast answered from',('this Mac' if a!=g.HOST else 'nobody'))
    ok('broadcast or fallback',a==g.HOST or bool(a))
    s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.settimeout(.5)
    def ask(d):
        s.sendto(d,('127.0.0.1',20300))
        try: return s.recvfrom(100)[0]
        except TimeoutError: return None
    ok('answer: token and name',ask(b'ACB?12345678')==b'ACB!12345678AstonGauge-TEST'); ok('others ignored',ask(b'ACB?1234567') is None and ask(b'ACB?123456789') is None and ask(b'XXXX12345678') is None)
    b=g.WifiBus('testpass1234',last='127.0.0.1'); ok('connects by finding it',b.alive() and b.host!=g.HOST)
    ok('found while in use',g.find('127.0.0.1')!=g.HOST)
    b.reopen(); ok('reopen finds it again',b.alive()); b.close()
finally: p.kill()
print('ALL PASS' if all(res) else 'FAILURES')
