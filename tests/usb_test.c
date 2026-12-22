#define CROSS_BUILD
#define main check_protocol
#include "protocol_test.c"
#undef main
#include "../src/device.c"
#include <stdlib.h>
#include <stdint.h>
static Device usb;
static Bus simulator;
static struct {
 uint64_t id;int devices,bad,opens,releases,probes;
 bool open,swap,scheduled;
 void *ctx;
 InputHandler callback;
} env;
const char kCFTypeDictionaryKeyCallBacks=1,kCFTypeDictionaryValueCallBacks=1;
void CFRelease(CFTypeRef p){ assert(p); }
unsigned char CFEqual(CFTypeRef a,CFTypeRef b){
 if((uintptr_t)a<65536||(uintptr_t)b<65536)return a==b;
 return strcmp(a,b)==0;
}
CFStringRef CFStringCreateWithCString(const void *a,const char *b,unsigned encoding){assert(encoding==0x600);return b;}
CFNumberRef CFNumberCreate(const void *a,long kind,const void *val){assert(kind==9);return (void*)(uintptr_t)*(int*)val;}
CFTypeRef CFDataCreate(const void *a,const uint8_t *v,long n){
 const uint8_t desc[]={5,1,9,0,161,1,21,0,37,255,117,8,149,64,25,1,41,8,129,6,25,1,41,8,145,2,192};
 assert(n==sizeof(desc)&&!memcmp(desc,v,n));return "descriptor";
}
CFDictionaryRef CFDictionaryCreate(const void *a,const void **keys,const void **values,long count,const void *k,const void *v){
 assert(count==2&&!strcmp(keys[0],"VendorID")&&!strcmp(keys[1],"ProductID"));
 assert(values[0]==(void*)0x716&&values[1]==(void*)0x5105);
 return "id";
}
long CFSetGetCount(CFSetRef s){return env.devices;}
void CFSetGetValues(CFSetRef s,const void **v){assert(env.devices==1);*v=&usb;}
CFRunLoopRef CFRunLoopGetCurrent(void){return &env;}
int CFRunLoopRunInMode(CFStringRef mode,double seconds,unsigned char one){
 assert(env.callback&&env.scheduled&&env.open);
 uint8_t packet[65];int n=0;
 while(usb.head!=usb.tail){
  int len=fake_next(&simulator,packet,500);
  env.callback(env.ctx,0,&usb,0,0,packet,len);n++;
 }
 if(n==0){
  const struct timespec d={.tv_sec=(int)seconds,.tv_nsec=(long)((seconds-(int)seconds)*1000000000)};
  nanosleep(&d,NULL);
 }
 return n?4:3;
}
IOHIDManagerRef IOHIDManagerCreate(const void *a,unsigned options){env.probes++;return &env;}
void IOHIDManagerSetDeviceMatching(IOHIDManagerRef m,CFDictionaryRef d){assert(!strcmp(d,"id"));}
CFSetRef IOHIDManagerCopyDevices(IOHIDManagerRef m){return env.devices?"set":NULL;}
CFTypeRef IOHIDDeviceGetProperty(IOHIDDeviceRef d,CFStringRef k){
 if(!strcmp(k,"ProductID"))return (void*)0x5105;
 if(!strcmp(k,"VendorID"))return (void*)0x0716;
 if(!strcmp(k,"Product"))return env.bad==1?"Other":"PDC005.DFU";
 if(!strcmp(k,"Manufacturer"))return "WITRN";
 if(!strcmp(k,"Transport"))return "USB";
 if(!strcmp(k,"MaxInputReportSize")||!strcmp(k,"MaxOutputReportSize"))return (void*)64;
 if(!strcmp(k,"ReportDescriptor"))return env.bad==2?"other":"descriptor";
 return NULL;
}
io_service_t IOHIDDeviceGetService(IOHIDDeviceRef d){return 42;}
int IORegistryEntryGetRegistryEntryID(io_service_t i,uint64_t *p){*p=env.id+(env.swap&&env.open);return 0;}
int IOHIDDeviceOpen(IOHIDDeviceRef d,unsigned options){assert(!env.open);env.open=true;env.opens++;return 0;}
int IOHIDDeviceClose(IOHIDDeviceRef d,unsigned options){assert(env.open&&!env.scheduled&&!env.callback);env.open=false;env.releases++;return 0;}
void IOHIDDeviceRegisterInputReportCallback(IOHIDDeviceRef d,uint8_t *buf,CFIndex size,InputHandler f,void *ctx){
 assert(!env.scheduled&&size==65&&env.open);env.ctx=ctx;env.callback=f;
}
void IOHIDDeviceScheduleWithRunLoop(IOHIDDeviceRef d,CFRunLoopRef loop,CFStringRef mode){assert(!env.scheduled);env.scheduled=true;}
void IOHIDDeviceUnscheduleFromRunLoop(IOHIDDeviceRef d,CFRunLoopRef loop,CFStringRef mode){assert(env.scheduled);env.scheduled=false;}
int IOHIDDeviceSetReport(IOHIDDeviceRef dev,IOHIDReportType type,CFIndex id,const uint8_t *data,CFIndex n){
 assert(env.open&&env.scheduled&&type==1&&id==0&&n==64);
 return !fake_send(&simulator,data);
}
static int phases;
static void record_step(void *ctx,ProgramStage stage){
 assert(ctx==&usb);
 assert((int)stage==++phases);
}
int main(void){
 Progress progress={record_step,&usb};
 uint64_t id=0;Snapshot s,out;bool risk=false;char problem[240];
 init(&usb);simulator=make_bus(&usb);
 assert(probe(&id)==MISSING);
 env.devices=2;assert(probe(&id)==MULTIPLE);
 env.devices=1;env.bad=1;assert(probe(&id)==MISMATCH);
 env.bad=2;assert(probe(&id)==MISMATCH);
 env.bad=0;assert(probe(&id)==MISMATCH);
 env.id=0x123456781234;assert(probe(&id)==FOUND&&id==env.id);
 assert(!operate(id+1,NULL,NULL,&s,&risk,problem,progress)&&!risk&&!env.opens);
 assert(operate(id,NULL,NULL,&s,&risk,problem,progress)&&!risk&&s.cache_ok&&s.kind==BLANK);
 assert(phases==0);usb.issued=0;env.swap=true;
 assert(!operate(id,&s,&x2,&out,&risk,problem,progress)&&!risk&&!usb.locks&&!usb.unlocks&&!usb.erases&&!usb.writes);
 assert(strstr(problem,"USB setup changed"));
 assert(phases==2);phases=0;env.swap=false;usb.issued=0;
 assert(operate(id,&s,&x2,&out,&risk,problem,progress)&&out.kind==SAVED);
 assert(phases==7);assert(usb.writes==1&&usb.erases==1&&usb.locks==1&&!memcmp(out.config,observed,12));
 usb.issued=0;usb.prefixed=true;
 assert(operate(id,NULL,NULL,&s,&risk,problem,progress)&&!risk&&s.kind==SAVED&&!memcmp(s.config,observed,12));
 assert(phases==7);
 assert(!env.open&&!env.scheduled&&!env.callback&&env.opens==env.releases);
 puts("PASS  Mock IOHID registration, descriptor, device guards, queue, swapped cable at unlock, write, lock, reconnect and 65-byte read");
}
