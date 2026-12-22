// Test-only stand-ins for the USB mock. The app built on macOS uses the system headers.
#include <stdint.h>
#include <stdbool.h>
typedef const void* CFTypeRef;
typedef const void* CFStringRef;
typedef const void* CFNumberRef;
typedef const void* CFDictionaryRef;
typedef const void* CFSetRef;
typedef void* CFRunLoopRef;
typedef long CFIndex;
typedef int IOReturn;
typedef unsigned IOHIDReportType,io_service_t;
typedef void *IOHIDDeviceRef,*IOHIDManagerRef;
enum {kCFStringEncodingASCII=0x600,kCFNumberIntType=9,kIOHIDReportTypeInput=0,kIOHIDReportTypeOutput=1};
extern const char kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks;
extern void CFRelease(CFTypeRef);
extern unsigned char CFEqual(CFTypeRef,CFTypeRef);
extern CFStringRef CFStringCreateWithCString(const void*,const char*,unsigned);
extern CFNumberRef CFNumberCreate(const void*,long,const void*);
extern CFTypeRef CFDataCreate(const void*,const uint8_t*,long);
extern CFDictionaryRef CFDictionaryCreate(const void*,const void**,const void**,long,const void*,const void*);
extern long CFSetGetCount(CFSetRef);
extern void CFSetGetValues(CFSetRef,const void**);
extern CFRunLoopRef CFRunLoopGetCurrent(void);
extern int CFRunLoopRunInMode(CFStringRef,double,unsigned char);
extern IOHIDManagerRef IOHIDManagerCreate(const void*,unsigned);
extern void IOHIDManagerSetDeviceMatching(IOHIDManagerRef,CFDictionaryRef);
extern CFSetRef IOHIDManagerCopyDevices(IOHIDManagerRef);
extern CFTypeRef IOHIDDeviceGetProperty(IOHIDDeviceRef,CFStringRef);
extern io_service_t IOHIDDeviceGetService(IOHIDDeviceRef);
extern int IORegistryEntryGetRegistryEntryID(io_service_t,uint64_t*);
extern int IOHIDDeviceOpen(IOHIDDeviceRef,unsigned);
extern int IOHIDDeviceClose(IOHIDDeviceRef,unsigned);
typedef void (*InputHandler)(void*,IOReturn,void*,IOHIDReportType,uint32_t,uint8_t*,CFIndex);
extern void IOHIDDeviceRegisterInputReportCallback(IOHIDDeviceRef,uint8_t*,CFIndex,InputHandler,void*);
extern void IOHIDDeviceScheduleWithRunLoop(IOHIDDeviceRef,CFRunLoopRef,CFStringRef);
extern void IOHIDDeviceUnscheduleFromRunLoop(IOHIDDeviceRef,CFRunLoopRef,CFStringRef);
extern int IOHIDDeviceSetReport(IOHIDDeviceRef,IOHIDReportType,CFIndex,const uint8_t*,CFIndex);
