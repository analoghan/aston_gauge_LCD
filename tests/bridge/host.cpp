#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <string>
#include <mutex>
#include <thread>
#include <chrono>
#include <iostream>
typedef void *TaskHandle_t; typedef std::mutex portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(m) (m)->lock()
#define portEXIT_CRITICAL(m) (m)->unlock()
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_INTERNAL 0
struct twai_message_t { uint32_t identifier; uint8_t extd, rtr, data_length_code; uint8_t data[8]; };
static auto T0=std::chrono::steady_clock::now();
static uint32_t us_base=0xFFFFFFFFu-3000000u;   // wraps 3 s into the test
uint64_t rawus(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-T0).count();}
uint32_t micros(){return us_base+(uint32_t)rawus();}
uint32_t millis(){return rawus()/1000;}
void delayMicroseconds(uint32_t us){auto e=rawus()+us;while(rawus()<e);}
void vTaskDelay(int ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
int xTaskCreatePinnedToCore(void(*f)(void*),const char*,int,void*a,int,TaskHandle_t*h,int){std::thread(f,a).detach();*h=(void*)1;return 1;}
void*heap_caps_malloc(size_t n,int){return malloc(n);} size_t heap_caps_get_free_size(int){return 0;} size_t heap_caps_get_largest_free_block(int){return 0;} TaskHandle_t wifi_task_handle=0; int uxTaskGetStackHighWaterMark(void*){return 0;}
void esp_fill_random(void*p,size_t n){arc4random_buf(p,n);}
struct Print{void printf(const char*f,...){va_list a;va_start(a,f);vprintf(f,a);va_end(a);fflush(stdout);}void println(const char*s){puts(s);fflush(stdout);}} Serial;
enum{WIFI_T_OFF,WIFI_T_STARTING,WIFI_T_ON,WIFI_T_FAILED}; char wifi_ssid[33]="AstonGauge-TEST"; const char*WIFI_STATE_NAMES[]={"off","starting","on"};
struct WifiHome{char ssid[33],pass[64];bool use;};WifiHome wifi_home_get(){return {};}void wifi_screen_name(char*o,size_t,const char*){*o=0;}void wifi_ip_text(char*o){*o=0;}volatile bool wifi_at_home=false;const char*wifi_why="";
volatile bool wifi_want=false; volatile uint8_t wifi_state=WIFI_T_OFF; char wifi_pass[13]="testpass1234";
void cmd_wifi(char*a,char*,Print&o){wifi_want=!strcmp(a,"on");if(wifi_want)wifi_state=WIFI_T_ON;o.println(wifi_want?"wifi: starting":"wifi: turning off");}
#include <map>
#include <CommonCrypto/CommonDigest.h>
static std::map<std::string,int> nvs; static int nvs_writes=0;
struct Preferences{bool begin(const char*,bool=false){return true;}void end(){}uint8_t getUChar(const char*k,uint8_t d){return nvs.count(k)?nvs[k]:d;}size_t putUChar(const char*k,uint8_t v){nvs[k]=v;nvs_writes++;return 1;}};
enum esp_reset_reason_t{ESP_RST_POWERON,ESP_RST_PANIC,ESP_RST_INT_WDT,ESP_RST_TASK_WDT,ESP_RST_WDT,ESP_RST_BROWNOUT}; static esp_reset_reason_t why=ESP_RST_POWERON;
esp_reset_reason_t esp_reset_reason(){return why;}
// ---- a simulated bus with devices, and the parts of CanConf.h the bridge uses
#include <deque>
#include <vector>
#include <functional>
typedef int esp_err_t; 
#define ESP_OK 0
static const uint8_t CC_TYPE=3,CC_PROTO=1; static const uint32_t CC_TIMEOUT_MS=1000;
static volatile uint16_t ccPrefix=0x1FFA; static uint16_t ccNode=1570; static uint8_t ccMac[6]={1,2,3,4,5,6};
volatile bool cc_ota_active=false,cc_ota_restarting=false; volatile uint16_t current_speed_x10=0;
static uint32_t ccResp=0; static bool ccRxBusy=false,ccTxBusy=false; static char ccRx[4200]; static uint32_t ccRxLen=0;
#include "local1.inc"
#include <zlib.h>
#include <atomic>
struct Upd{std::string tag,fw,other,img;uint32_t size=0;std::string sha;bool active=false,ready=false,trial=false;int drops=0,blocks=0;uint64_t born=0;int trialS=120;
 std::string info(int node,const char*type){char b[400];snprintf(b,sizeof b,"I{\"type\":\"%s\",\"fw\":\"%s\",\"node\":%d,\"name\":\"\",\"slot\":\"app0\",\"slotMax\":3342336,\"pendingConfirm\":%d,\"probation\":%d,\"other\":\"app1\",\"otherFw\":\"%s\",\"otherKnown\":1}",type,fw.c_str(),node,trial,trial?trialS:0,other.c_str());return b;}
 // returns the answer; "" = lose it; restart: the caller restarts into fw
 std::string step(const std::string&q,bool&restart){auto be=[&](int i){return (uint32_t)(uint8_t)q[i]<<24|(uint8_t)q[i+1]<<16|(uint8_t)q[i+2]<<8|(uint8_t)q[i+3];};char o=q[1];
  if(o=='b'){size=be(2);sha=q.substr(6,32);img.clear();active=true;ready=false;blocks=0;return "U{\"ok\":1,\"block\":4096}";}
  if(o=='d'){if(!active)return "Eno update in progress";uint32_t off=be(2),crc=be(6);char b[90];if(off!=img.size()){snprintf(b,90,"U{\"ok\":0,\"at\":%d,\"msg\":\"wrong offset\"}",(int)img.size());return b;}
   std::string d=q.substr(10);if(crc32(0,(const Bytef*)d.data(),d.size())!=crc)return "U{\"ok\":0,\"at\":"+std::to_string(img.size())+",\"msg\":\"crc\"}";img+=d;blocks++;if(drops&&blocks==3){drops--;return "";}return "U{\"ok\":1,\"at\":"+std::to_string(img.size())+"}";}
  if(o=='e'){unsigned char m[32];CC_SHA256(img.data(),img.size(),m);active=false;if(img.size()!=size||memcmp(m,sha.data(),32))return "ESHA-256 mismatch";size_t p=img.find(tag);std::string v=img.substr(p+tag.size());v=v.substr(0,v.find(':'));other=v;ready=true;return "U{\"ok\":1,\"ready\":1,\"version\":\""+v+"\"}";}
  if(o=='a'||o=='r'){if(o=='a'&&!ready)return "Eno verified update";std::swap(fw,other);trial=true;ready=false;restart=true;return "U{\"ok\":1,\"restarting\":1,\"version\":\""+fw+"\"}";}
  if(o=='c'){bool w=trial;trial=false;return std::string("U{\"ok\":1,\"confirmed\":")+(w?"1":"0")+",\"fw\":\""+fw+"\"}";}
  if(o=='x'){active=false;return "U{\"ok\":1}";}return "Eunknown";}};
static Upd gu={"ASTONGAUGE-FW:AstonGauge:","1.7.0-sim","1.4.0"};static int gdown=4000;static std::atomic<bool> grestart{false};
static void ccDispatch(){ std::string r(ccRx,ccRxLen);
  if(r=="I"){auto j=gu.info(1570,"Aston Gauge");ccSend(j.data(),j.size());return;}
  if(r[0]=='U'){bool rs=false;auto j=gu.step(r,rs);cc_ota_active=gu.active;if(rs){gu.trialS=300;grestart=true;}ccSend(j.data(),j.size());return;}
  if(r.rfind("Cslow",0)==0)vTaskDelay(2500); if(r.rfind("Cbig ",0)==0){int n=atoi(r.c_str()+5);std::string o="R";for(int i=0;i<n;i++)o+=char('a'+i%26);ccSend(o.data(),o.size());return;}
  std::string o="Rgauge:"+r.substr(1);ccSend(o.data(),o.size()); }
#include "local2.inc"
void bridge_frame(const twai_message_t &m);
static std::mutex busm; static std::deque<std::pair<uint64_t,twai_message_t>> busq; static std::vector<twai_message_t> txlog; static bool bus_dead=false;
esp_err_t can_transmit(const twai_message_t*m,int){ if(bus_dead)return 1; std::lock_guard<std::mutex> l(busm);busq.push_back({rawus(),*m});txlog.push_back(*m);return 0;}
static bool ccFrame(uint32_t id,const uint8_t*d,uint8_t n,uint32_t w=20){twai_message_t m={};m.extd=1;m.identifier=id;m.data_length_code=8;memcpy(m.data,d,n);for(int i=n;i<8;i++)m.data[i]=0xCC;if(can_transmit(&m,w))return false;bridge_frame(m);return true;}
static int umin=1000000;
struct Dev{uint16_t node;uint8_t type;bool deaf;std::string rx;size_t want=0;uint8_t seq=0;uint64_t last=0;std::string tx;size_t pos=0;uint8_t tseq=0;bool wfc=false,sending=false;uint64_t next=0,gap=0;int mingap=1e9;int bs=0,got=0;int skip=-1;bool lost1=false;Upd u;uint64_t off_until=0;};
static std::vector<Dev> devs={{100,2,false},{200,1,true}}; static int devsetup=[]{devs[0].u.tag="ASTONBCM-FW:AstonCANBCM:";devs[0].u.fw="1.2.3";devs[0].u.other="1.0.0";devs[1].u.tag="CANISO-FW:CanIsolatorC6:";devs[1].u.fw="1.2.3";return 0;}(); static bool gate=false; static uint64_t gate_until=0;
static void dtx(uint32_t id,const uint8_t*d,int n){twai_message_t m={};m.extd=1;m.identifier=id;m.data_length_code=8;memcpy(m.data,d,n);bridge_frame(m);}
static void reply(Dev&v,std::string r){uint8_t d[8]={0};uint32_t id=0x1FFA3000u|v.node;if(r.size()<=7){d[0]=r.size();memcpy(d+1,r.data(),r.size());dtx(id,d,8);return;}
  int k;uint32_t n=r.size();if(n<=4095){d[0]=0x10|n>>8;d[1]=n;k=2;}else{d[0]=0x10;d[2]=n>>24;d[3]=n>>16;d[4]=n>>8;d[5]=n;k=6;}memcpy(d+k,r.data(),8-k);v.tx=r;v.pos=8-k;v.tseq=1;v.wfc=true;dtx(id,d,8);}
static void handle(Dev&v){std::string q=v.rx;v.rx.clear();if(q=="I"){reply(v,v.u.info(v.node,"dev"));return;} if(q[0]=='U'){bool rs=false;auto j=v.u.step(q,rs);if(j.size())reply(v,j);if(rs)v.off_until=rawus()+2000000;return;}
  std::string c=q.substr(1);if(c.rfind("big ",0)==0||c.rfind("skip ",0)==0){int n=atoi(c.c_str()+c.find(' '));std::string o="R";for(int i=0;i<n;i++)o+=char('a'+i%26);v.skip=c[0]=='s'?20:-1;reply(v,o);return;}
  if(c=="mute")return; if(c=="refuse"){reply(v,"Enot allowed here");return;} if(c=="gap"){reply(v,"R"+std::to_string(v.mingap));return;}
  reply(v,"R"+c);}
static void devthread(){for(;;){std::pair<uint64_t,twai_message_t> e;bool have=false;{std::lock_guard<std::mutex> l(busm);if(!busq.empty()){e=busq.front();busq.pop_front();have=true;}}
  uint64_t now=rawus();
  if(have){auto&m=e.second;if(!m.extd){if(m.identifier==0x7FE)gate_until=now+60000000;}
    else{int fn=(m.identifier>>12)&15,node=m.identifier&0xFFF;for(auto&v:devs){if(v.deaf&&now>gate_until)continue; if(now<v.off_until&&now>v.off_until-1900000)continue;
      if(fn==0){uint8_t d[8]={v.type,1,0xAA,0xBB,0,0,0,(uint8_t)v.node};dtx(0x1FFA1000u|v.node,d,8);continue;}
      if(fn!=2||node!=v.node)continue;uint8_t*d=m.data;int p=d[0]>>4;
      if(p==0){v.rx.assign((char*)d+1,d[0]&15);handle(v);}
      else if(p==1){if(v.lost1){v.lost1=false;continue;}int k=2;v.want=(d[0]&15)<<8|d[1];if(!v.want){v.want=d[2]<<24|d[3]<<16|d[4]<<8|d[5];k=6;}v.rx.assign((char*)d+k,8-k);v.seq=1;v.last=0;v.mingap=1e9;v.got=0;uint8_t f[3]={0x30,(uint8_t)v.bs,(uint8_t)(d[k]=='U'?0xF5:1)};dtx(0x1FFA3000u|v.node,f,3);}
      else if(p==2){if((d[0]&15)!=(v.seq&15)){printf("BUG: request out of order\n");continue;}v.seq++;if(v.last)v.mingap=std::min(v.mingap,(int)(e.first-v.last));v.last=e.first;v.rx.append((char*)d+1,std::min<size_t>(7,v.want-v.rx.size()));if(v.rx.size()>=v.want){if(v.rx[0]=='U'&&v.want>1000)umin=std::min(umin,v.mingap);handle(v);}else if(v.bs&&++v.got%v.bs==0){uint8_t f[3]={0x30,(uint8_t)v.bs,1};dtx(0x1FFA3000u|v.node,f,3);}}
      else if(p==3&&v.wfc){v.wfc=false;v.sending=true;v.gap=d[2]*1000;v.next=now;}}}}
  for(auto&v:devs)if(v.sending&&now>=v.next){uint8_t d[8]={0};if(v.skip==v.tseq){v.tseq++;v.skip=-1;}d[0]=0x20|(v.tseq&15);size_t n=std::min<size_t>(7,v.tx.size()-v.pos);memcpy(d+1,v.tx.data()+v.pos,n);dtx(0x1FFA3000u|v.node,d,8);v.pos+=n;v.tseq++;v.next=now+v.gap;if(v.pos>=v.tx.size())v.sending=false;}
  if(!have)std::this_thread::sleep_for(std::chrono::microseconds(100));}}
#include "Bridge.h"
int main(){std::thread([]{for(;;){if(grestart){vTaskDelay(500);wifi_state=WIFI_T_OFF;vTaskDelay(gdown);wifi_state=WIFI_T_ON;grestart=false;}vTaskDelay(10);}}).detach();std::thread(devthread).detach();std::thread([]{for(;;){ccLocalService();vTaskDelay(1);}}).detach(); signal(SIGPIPE,SIG_IGN); std::string l;
 while(std::getline(std::cin,l)){
  if(l=="on"||l=="off"){char b[8];strcpy(b,l.c_str());cmd_bridge(b,nullptr,Serial);if(!wifi_want)wifi_state=WIFI_T_OFF;}
  else if(l=="status")cmd_bridge(nullptr,nullptr,Serial);
  else if(l.rfind("gen ",0)==0){ // gen <count> <per ms>
   int n,r;sscanf(l.c_str(),"gen %d %d",&n,&r);
   for(int i=0;i<n;i++){twai_message_t m={};m.extd=i&1;m.identifier=(i&1)?0x1FFA0000u+(i&0xFFFF):(i%0x800);m.rtr=0;m.data_length_code=i%9;for(int k=0;k<8;k++)m.data[k]=(i>>(8*(k%4)))&0xFF;bridge_frame(m);if(i%r==r-1)vTaskDelay(1);}
   Serial.println("gen done");}
  else if(l=="nvs")Serial.printf("nvs on=%d writes=%d\n",nvs["on"],nvs_writes);
  else if(l.rfind("boot ",0)==0){why=(esp_reset_reason_t)atoi(l.c_str()+5);Serial.printf("start=%d\n",bridge_start_saved());}
  else if(l.rfind("speed ",0)==0){current_speed_x10=atoi(l.c_str()+6);Serial.println("ok");}
  else if(l.rfind("ota ",0)==0){cc_ota_active=atoi(l.c_str()+4);Serial.println("ok");}
  else if(l.rfind("dead ",0)==0){bus_dead=atoi(l.c_str()+5);Serial.println("ok");}
  else if(l.rfind("bs ",0)==0){devs[0].bs=atoi(l.c_str()+3);Serial.println("ok");}
  else if(l=="drop")  {devs[0].u.drops=1;gu.drops=0;Serial.println("ok");}
  else if(l=="umin"){Serial.printf("umin %d\n",umin);}
  else if(l.rfind("gdown ",0)==0){gdown=atoi(l.c_str()+6);Serial.println("ok");}
  else if(l=="lose"){devs[0].lost1=true;Serial.println("ok");}
  else if(l=="sleepdev"){gate_until=0;br_woken=false;Serial.println("ok");}
  else if(l=="txlog"){std::lock_guard<std::mutex> g(busm);int bad=0,wake=0;for(auto&m:txlog){if(!m.extd){if(m.identifier==0x7FE&&!memcmp(m.data,"\xD1\x01WAKE\0\0",8))wake++;else bad++;}else{int fn=(m.identifier>>12)&15;if(m.identifier>>16!=0x1FFA||(fn!=0&&fn!=2))bad++;}}Serial.printf("tx %d bad %d wake %d\n",(int)txlog.size(),bad,wake);txlog.clear();}
  else if(l=="quit")break;
 } _exit(0);}
