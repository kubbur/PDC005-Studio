// A session owns a single IOHIDDevice on its current thread and a private run-loop mode.
#include "device.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#ifdef CROSS_BUILD
#include "macio.h"
#else
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDManager.h>
#endif
typedef struct {
    IOHIDManagerRef manager;
    IOHIDDeviceRef device;
    CFSetRef devices;
    CFRunLoopRef loop;
    CFStringRef mode;
    uint64_t unit;
    unsigned count;
    bool broken,opened,scheduled;
    uint8_t buffer[65], messages[32][65], sizes[32];
} Link;

static CFStringRef string(const char *s) {
    return CFStringCreateWithCString(NULL,s,kCFStringEncodingASCII);
}
static bool same(IOHIDDeviceRef d,const char *key,CFTypeRef expected) {
    CFStringRef str=string(key);
    CFTypeRef value=IOHIDDeviceGetProperty(d,str);
    bool match=value && expected && CFEqual(value,expected);
    CFRelease(str);
    if(expected) CFRelease(expected);
    return match;
}
static CFNumberRef number(int n) {
    return CFNumberCreate(NULL,kCFNumberIntType,&n);
}
static int inspect(Link *l) {
    l->manager=IOHIDManagerCreate(NULL,0);
    if(!l->manager) return MISMATCH;
    CFStringRef a=string("VendorID"),b=string("ProductID");
    CFNumberRef v=number(0x0716),p=number(0x5105);
    const void *keys[]={a,b},*vals[]={v,p};
    CFDictionaryRef m=CFDictionaryCreate(NULL,keys,vals,2,
                                &kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    if(m) IOHIDManagerSetDeviceMatching(l->manager,m);
    CFRelease(a); CFRelease(b); CFRelease(v); CFRelease(p);
    if(!m) return MISMATCH;
    CFRelease(m);
    l->devices=IOHIDManagerCopyDevices(l->manager);
    if(!l->devices || !CFSetGetCount(l->devices)) return MISSING;
    if(CFSetGetCount(l->devices)!=1) return MULTIPLE;
    const void *first=NULL;
    CFSetGetValues(l->devices,&first);
    IOHIDDeviceRef dev=l->device=(IOHIDDeviceRef)first;
    static const uint8_t descriptor[]={0x05,1,0x09,0,0xa1,1,0x15,0,0x25,0xff,0x75,8,0x95,0x40,
                                        0x19,1,0x29,8,0x81,6,0x19,1,0x29,8,0x91,2,0xc0};
    if(!dev || !same(dev,"ProductID",number(0x5105)) || !same(dev,"VendorID",number(0x0716)) ||
       !same(dev,"Product",string("PDC005.DFU")) || !same(dev,"Manufacturer",string("WITRN")) ||
       !same(dev,"Transport",string("USB")) || !same(dev,"MaxInputReportSize",number(64)) ||
       !same(dev,"MaxOutputReportSize",number(64)) ||
       !same(dev,"ReportDescriptor",CFDataCreate(NULL,descriptor,sizeof descriptor))) return MISMATCH;
    io_service_t service=IOHIDDeviceGetService(dev);
    if(!service || IORegistryEntryGetRegistryEntryID(service,&l->unit) || !l->unit) return MISMATCH;
    return FOUND;
}
static void finish(Link *l) {
    if(l->scheduled) {
        IOHIDDeviceUnscheduleFromRunLoop(l->device,l->loop,l->mode);
        IOHIDDeviceRegisterInputReportCallback(l->device,l->buffer,sizeof l->buffer,NULL,NULL);
    }
    if(l->opened) IOHIDDeviceClose(l->device,0);
    if(l->mode) CFRelease(l->mode);
    if(l->devices) CFRelease(l->devices);
    if(l->manager) CFRelease(l->manager);
}
int probe(uint64_t *unit) {
    Link l={0};
    int status=inspect(&l);
    *unit=status==FOUND ? l.unit : 0;
    finish(&l);
    return status;
}
static void incoming(void *context,IOReturn result,void *sender,IOHIDReportType type,
                     uint32_t reportID,uint8_t *data,CFIndex length) {
    (void)sender;
    Link *l=context;
    if(result || type!=kIOHIDReportTypeInput || reportID || !data ||
       (length!=64 && length!=65) || l->count>=32) { l->broken=true; return; }
    memcpy(l->messages[l->count],data,(size_t)length);
    l->sizes[l->count++]=(uint8_t)length;
}
static bool confirm_unit(Bus *b) {
    Link *l=b->ctx;
    uint64_t attached=0;
    return !l->broken && !l->count && probe(&attached)==FOUND && attached==b->unit;
}
static bool transmit(Bus *bus,const uint8_t data[64]) {
    Link *l=bus->ctx;
    bool closing=data[8]==4;
    if(!closing && (l->broken || l->count)) {
        snprintf(bus->error,sizeof bus->error,"Unexpected report. Close other cable utilities.");
        return false;
    }
    // ID zero is separate on macOS. The first byte of the payload is 0xff.
    IOReturn result=IOHIDDeviceSetReport(l->device,kIOHIDReportTypeOutput,0,data,64);
    if(result && !bus->error[0]) snprintf(bus->error,sizeof bus->error,"USB send failed (0x%08x).",(unsigned)result);
    return !result;
}
static double nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000.0 + ts.tv_nsec/1e6;
}
static int receive(Bus *bus,uint8_t data[65],unsigned timeout) {
    Link *l=bus->ctx;
    double until=nowMs()+timeout;
    while(!l->count && !l->broken) {
        double remain=until-nowMs();
        if(remain<=0) return 0;
        int status=CFRunLoopRunInMode(l->mode,remain/1000.0,true);
        if((status==1 || status==2) && !l->count) return -1;
    }
    if(l->broken) return -1;
    unsigned n=l->sizes[0];
    memcpy(data,l->messages[0],n);
    if(--l->count) {
        memmove(l->messages,l->messages+1,l->count*sizeof l->messages[0]);
        memmove(l->sizes,l->sizes+1,l->count);
    }
    return (int)n;
}
bool operate(uint64_t unit,const Snapshot *old,const Profile *next,Snapshot *out,
             bool *attempted,char problem[240],Progress progress) {
    Link l={0};
    Bus b={.ctx=&l,.progress=progress,.before_unlock=confirm_unit,.send=transmit,.next=receive};
    bool ok=false;
    if(next && progress.notify)progress.notify(progress.context,STAGE_CONNECT);
    int status=inspect(&l);
    if(status!=FOUND || unit!=l.unit) {
        snprintf(b.error,sizeof b.error,"Cable changed or disconnected. Connect just one cable and read again.");
    } else if(!pdc_selftest()) {
        snprintf(b.error,sizeof b.error,"Protocol self-test failed. No commands sent.");
    } else {
        b.unit=l.unit;
        l.mode=string("PDC005StudioHID");
        l.loop=CFRunLoopGetCurrent();
        IOReturn result=IOHIDDeviceOpen(l.device,0);
        l.opened=!result;
        if(!l.opened || !l.mode || !l.loop) {
            snprintf(b.error,sizeof b.error,"Cannot open USB device (0x%08x). Check USB permission and close other utilities.",(unsigned)result);
        } else {
            IOHIDDeviceRegisterInputReportCallback(l.device,l.buffer,sizeof l.buffer,incoming,&l);
            IOHIDDeviceScheduleWithRunLoop(l.device,l.loop,l.mode);
            l.scheduled=true;
            (void)CFRunLoopRunInMode(l.mode,0.025,true);
            ok=next ? pdc_program(&b,old,*next,out) : pdc_read(&b,out);
            if(ok && (l.broken || l.count)) {
                snprintf(b.error,sizeof b.error,"Unexpected final report. Verification incomplete.");
                ok=false;
            }
        }
    }
    finish(&l);
    *attempted=b.attempted;
    snprintf(problem,240,"%s",b.error[0]?b.error:"USB operation interrupted.");
    return ok;
}
