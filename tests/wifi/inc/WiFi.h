#pragma once
// A router (sim_router*) and the calls GaugeWifi.h makes. Time runs 100x.
enum{WIFI_OFF,WIFI_STA,WIFI_AP,WIFI_AP_STA};enum{WL_DISCONNECTED=6,WL_CONNECTED=3};enum{WIFI_AUTH_WPA2_PSK=3};
enum arduino_event_id_t{ARDUINO_EVENT_WIFI_STA_DISCONNECTED=5};struct arduino_event_info_t{struct{uint8_t reason;}wifi_sta_disconnected;};
enum{WIFI_REASON_AUTH_EXPIRE=2,WIFI_REASON_MIC_FAILURE=14,WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT=15,WIFI_REASON_NO_AP_FOUND=201,WIFI_REASON_AUTH_FAIL=202,WIFI_REASON_HANDSHAKE_TIMEOUT=204,WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY=210,WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD=211,WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD=212};
struct String{std::string v;String(const char*c=""):v(c){}String(std::string s):v(s){}size_t length()const{return v.size();}const char*c_str()const{return v.c_str();}};
struct IPAddress{uint32_t a;IPAddress(uint32_t x=0):a(x){}operator uint32_t()const{return a;}String toString(){char b[20];snprintf(b,20,"%u.%u.%u.%u",a&255,a>>8&255,a>>16&255,a>>24);return String(b);}};
extern std::atomic<bool> router;extern std::string router_pw;extern std::atomic<int> stations,joins,scans,hosts,apdown;extern std::atomic<bool> apfail;
struct W{int m=0;std::string s,p;std::function<void(arduino_event_id_t,arduino_event_info_t)>cb;uint32_t t0=0,ev=0;bool begun=false,sta=false;std::atomic<bool> ap{false};
 void persistent(bool){}void setHostname(const char*){}template<class F>void onEvent(F f,int){cb=f;}bool mode(int x){if(x==WIFI_OFF||x==WIFI_STA){if(ap)apdown++;ap=false;}if(x==WIFI_OFF||x==WIFI_AP)begun=sta=false;m=x;return true;}
 void softAPdisconnect(bool){if(ap)apdown++;ap=false;}void disconnect(bool){begun=sta=false;}void setSleep(bool){}void setAutoReconnect(bool){}
 void begin(const char*a,const char*b){joins++;s=a;p=b?b:"";begun=true;t0=ev=millis();}
 int status(){if(!begun)return WL_DISCONNECTED;bool good=router&&s=="Home \"x\""&&p==router_pw;if(!good){sta=false;if(millis()-ev>3000){ev=millis();arduino_event_info_t i;i.wifi_sta_disconnected.reason=!router||s!="Home \"x\""?201:15;cb(ARDUINO_EVENT_WIFI_STA_DISCONNECTED,i);}t0=millis();return WL_DISCONNECTED;}if(!sta&&millis()-t0>2000)sta=true;return sta?WL_CONNECTED:WL_DISCONNECTED;}
 IPAddress localIP(){return IPAddress(0x3201A8C0);}IPAddress softAPIP(){return IPAddress(0x0104A8C0);}int RSSI(){return -61;}int softAPgetStationNum(){return stations;}
 bool softAP(const char*,const char*,int,int,int,bool,int){if(apfail)return false;hosts++;ap=true;return true;}
 int scanNetworks(bool,bool,bool,int,int,const char*n){scans++;return router&&!strcmp(n,"Home \"x\"");}void scanDelete(){}} ;
extern W WiFi;
