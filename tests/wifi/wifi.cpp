#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <cctype>
#include <mutex>
#include <string>
#include <thread>
typedef void*TaskHandle_t;typedef std::mutex portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(m) (m)->lock()
#define portEXIT_CRITICAL(m) (m)->unlock()
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define pdTRUE 1
#define MALLOC_CAP_INTERNAL 0
static auto T0=std::chrono::steady_clock::now();
uint32_t millis(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-T0).count()/10;}   // 100x
void real(int us){std::this_thread::sleep_for(std::chrono::microseconds(us));}
void vTaskDelay(int ms){real(ms*10);} void ulTaskNotifyTake(int,int ms){real(ms*10);} void xTaskNotifyGive(void*){}
int xTaskCreatePinnedToCore(void(*f)(void*),const char*,int,void*a,int,TaskHandle_t*h,int){*h=(void*)1;std::thread(f,a).detach();return 1;}
size_t heap_caps_get_free_size(int){return 0;}size_t heap_caps_get_largest_free_block(int){return 0;}void esp_efuse_mac_get_default(uint8_t*m){for(int i=0;i<6;i++)m[i]=i*17;}uint32_t esp_random(){return arc4random();}
struct Print{std::string s;bool echo=false;void add(const char*b){s+=b;}void printf(const char*f,...){char b[600];va_list a;va_start(a,f);vsnprintf(b,600,f,a);va_end(a);add(b);}void print(const char*x){add(x);}void println(const char*x=""){add(x);add("\n");}} Serial;
std::map<std::string,std::string> nvs;std::mutex nm;bool nvsfail=false;
#include "WiFi.h"
struct Preferences{bool begin(const char*,bool=false){return true;}void end(){}String getString(const char*k,const char*d){return nvs.count(k)?String(nvs[k]):String(d);}size_t getString(const char*k,char*b,size_t n){if(!nvs.count(k))return 0;snprintf(b,n,"%s",nvs[k].c_str());return 1;}size_t putString(const char*k,const char*v){if(nvsfail)return 0;nvs[k]=v;return strlen(v);}uint8_t getUChar(const char*k,int d){return nvs.count(k)?nvs[k][0]:d;}size_t putUChar(const char*k,uint8_t v){nvs[k]=std::string(1,(char)v);return 1;}void remove(const char*k){nvs.erase(k);}};
bool over=false;static bool ccOverWifi(){return over;}
std::atomic<bool> router{true};std::string router_pw="secret pass";std::atomic<int> stations{0},joins{0},scans{0},hosts{0},apdown{0};std::atomic<bool> apfail{false};W WiFi;
#include "GaugeWifi.h"
int bad=0;void ok(const char*n,bool c,std::string x=""){printf("%s %s %s\n",c?"PASS":"FAIL",n,c?"":x.c_str());bad+=!c;}
std::string cmd(std::string l){char b[200];snprintf(b,200,"%s",l.c_str());char*sv=0;char*a=strtok_r(b," \t",&sv);char*r=strtok_r(0,"",&sv);Print o;cmd_wifi(a,r,o);return o.s;}
bool until(std::function<bool()>f,int ms){uint32_t t=millis();while(millis()-t<(uint32_t)ms){if(f())return true;real(50);}return f();}
bool has(std::string a,const char*b){return a.find(b)!=std::string::npos;}
int main(){
 auto on=[]{return wifi_state==WIFI_T_ON;};auto home=[&]{return on()&&wifi_at_home;};auto own=[&]{return on()&&!wifi_at_home;};
 ok("off at first",has(cmd(""),"Wi-Fi off")&&!wifi_task_handle);
 ok("home without a network refused",has(cmd("home"),"no home network yet"));
 for(auto x:{"home MyNet pw","home \"\" \"12345678\"","home \"a\" \"12345678\" x","home \"a","home \"123456789012345678901234567890123\"","home \"a\" \"1234567890123456789012345678901234567890123456789012345678901234\""})ok(x,has(cmd(x),"in quotes"),cmd(x));
 ok("short password",has(cmd("home \"a\" \"1234567\""),"8 to 63"));ok("nothing saved by those",!nvs.count("hssid"));
 cmd("on");ok("hosts its own by default",until(own,5000)&&hosts==1);std::string s=cmd("");ok("own network text",has(s,"network AstonGauge-4455, address 192.168.4.1")&&has(s,wifi_pass)&&strlen(wifi_pass)==12,s);std::string key=wifi_pass;
 stations=1;s=cmd("home \"Home \\\"x\\\"\" \"secret pass\"");ok("home saved",has(s,"saved")&&nvs["hssid"]=="Home \"x\""&&nvs["hpass"]=="secret pass",s);ok("password not repeated",!has(s,"secret"));
 real(5000);ok("answer goes out before the radio moves",own());ok("then joins home, even with a computer on",until(home,8000));stations=0;
 s=cmd("");ok("home text",has(s,"joined home network \"Home \"x\"\" as AstonGauge-4455, address 192.168.1.50, signal -61")&&has(s,key.c_str())&&!has(s,"secret"),s);
 s=cmd("json");ok("json",has(s,"\"use\":\"home\",\"atHome\":true")&&has(s,"\"home\":\"Home \\\"x\\\"\"")&&has(s,"\"ip\":\"192.168.1.50\"")&&!has(s,"secret"),s);
 over=true;ok("key not sent over the home network",!has(cmd(""),key.c_str())&&!has(cmd("json"),key.c_str()));over=false;
 router=false;real(50000);ok("a short dropout: stays",on()&&wifi_at_home);router=true;real(40000);ok("and joins again by itself",home()&&hosts==1);
 router=false;ok("home gone: its own",until(own,45000)&&hosts==2);ok("says why",has(cmd(""),"own for now: not found"),cmd(""));over=true;ok("key shown again on its own",has(cmd(""),key.c_str()));over=false;
 int sc=scans,h=hosts;ok("looks for home about every minute",until([&]{return scans>=sc+2;},140000));ok("without dropping its own",hosts==h&&own());
 stations=1;sc=scans;real(1300000/10*10);ok("not while someone is connected",scans-sc<=1&&own());router=true;real(700000);ok("home back, still someone on: stays",own());stations=0;ok("then home",until(home,80000));
 router_pw="changed it";real(400000);ok("password changed at home: its own",until(own,45000));ok("says wrong password",has(cmd(""),"wrong password"));int j=joins;real(1200000);ok("doesn't keep trying a wrong one",joins==j&&own());
 cmd("home \"Home \\\"x\\\"\" \"changed it\"");ok("right password: joins",until(home,9000));
 cmd("own");ok("own on request",until(own,6000));ok("home kept",nvs["hssid"]=="Home \"x\""&&has(cmd("json"),"\"use\":\"own\""));sc=scans;real(700000);ok("and doesn't look",scans==sc);
 cmd("home");ok("back home",until(home,9000));cmd("off");ok("off",until([]{return wifi_state==WIFI_T_OFF;},4000));
 router=false;cmd("on");real(30000);cmd("off");ok("off while joining",until([]{return wifi_state==WIFI_T_OFF;},3000)&&!wifi_want);
 router=true;cmd("on");ok("remembered network at the next on",until(home,9000));cmd("forget");ok("forget",until(own,6000)&&!nvs.count("hssid")&&!nvs.count("hpass")&&!wifi_home.pass[0]);ok("same key all along",key==wifi_pass);
 nvsfail=true;ok("flash error told",has(cmd("home \"b\" \"12345678\""),"couldn't save"));nvsfail=false;WifiHome x;wifi_home_load();ok("...and not half used",!wifi_home_get().use);
 cmd("off");until([]{return wifi_state==WIFI_T_OFF;},4000);apfail=true;cmd("on");ok("radio fault: failed",until([]{return wifi_state==WIFI_T_FAILED;},4000)&&!wifi_want);
 char n[24];wifi_screen_name(n,24,"My_Home");ok("screen name",!strcmp(n,"My-Home"),n);wifi_screen_name(n,24,"Caf\xc3\xa9");ok("accents",!strcmp(n,"Caf-"),n);wifi_screen_name(n,24,"12345678901234567890");ok("20 fit",strlen(n)==20&&n[19]=='0',n);wifi_screen_name(n,24,"A very long network name indeed");ok("long",strlen(n)==20&&!strcmp(n+18,".."),n);
 ok("no home password in the log",!has(Serial.s,"secret")&&!has(Serial.s,"changed it"));
 puts(bad?"FAILURES":"ALL PASS");fflush(stdout);_Exit(bad);}
