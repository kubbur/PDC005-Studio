// PDC005 140 W, firmware 1.1. Wire format from k96e/PDC005_Config
// 6fa0f986d93f47e154ef14516d3564ab849f621c and the tested macOS reader.
// This translation unit has no generic external command or address interface.
#include "protocol.h"
#include <string.h>
#include <time.h>
#include <stdio.h>

static uint8_t sum(const uint8_t *p,size_t n) {
    unsigned acc=0;
    while (n--) acc+=*p++;
    return (uint8_t)acc;
}
static bool filled(const uint8_t *p,size_t n,uint8_t v) {
    while (n--) if (*p++!=v) return false;
    return true;
}
static bool supported(int v) {
    return v==5000 || v==9000 || v==12000 || v==15000 || v==20000 || v==28000;
}
bool pdc_valid(Profile p) {
    if (p.mode<0 || p.mode>3 || (unsigned)p.emark>1 || (unsigned)p.epr>1) return false;
    if (p.mv<5000 || p.mv>28000 || p.mv%20 || (p.mode>=2 && !supported(p.mv))) return false;
    if ((p.mode&1) ? (p.ma<50 || p.ma>5000 || p.ma%50) : p.ma!=0) return false;
    if (p.mv>20000 && !(p.emark && p.epr)) return false;
    if ((p.ma>3000 || p.epr) && !p.emark) return false;
    if (p.mv>20000 && (p.mv%100)) return false;
    return true;
}
bool pdc_encode(Profile p,uint8_t dest[REC]) {
    if (!pdc_valid(p)) return false;
    uint8_t r[REC]={(uint8_t)p.mode,(uint8_t)p.emark,(uint8_t)p.epr,
        (uint8_t)p.mv,(uint8_t)(p.mv>>8),(uint8_t)p.ma,(uint8_t)(p.ma>>8)};
    r[11]=(uint8_t)(sum(r,11)+0xa5);
    memcpy(dest,r,REC);
    return true;
}
RecordKind pdc_decode(const uint8_t d[REC],Profile *out) {
    *out=(Profile){0};
    if(filled(d,REC,255)) return BLANK;
    if(!filled(d+7,4,0) || (uint8_t)(sum(d,11)+0xa5)!=d[11]) return INVALID;
    Profile p={d[0],d[1],d[2],d[3]+256*d[4],d[5]+256*d[6]};
    if(!pdc_valid(p)) return INVALID;
    *out=p;
    return SAVED;
}
bool pdc_cache_valid(const uint8_t d[CAPS]) {
    return !memcmp(d,"\x78\x56\x34\x12",4) && d[48]<=7 && d[49]<=4 &&
           (uint8_t)(sum(d,50)+0xa5)==d[50];
}

enum { ACK=2, PING=3, LOCK=4, UNLOCK=5, ERASE=8, WRITE=9, DIRECT=10, BLOCK=11 };
static const uint8_t version[]={0,0x30,0,8,1};
static const uint8_t setting[]={0,0xec,0,8,12,0};
static const uint8_t region[]={0,0xec,0,8,0,4};
static const uint8_t profiles[]={0,0xe8,0,8,51,0};
static unsigned millis(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (unsigned)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000);
}
static bool fail(Bus *b,const char *msg) {
    if(!b->error[0]) snprintf(b->error,sizeof b->error,"%s",msg);
    return false;
}
static bool frame(uint8_t out[REPORT],unsigned t,int cmd,const uint8_t *data,size_t n) {
    if(n>52) return false;
    memset(out,0,REPORT);
    out[0]=0xff; out[1]=0x55;
    out[2]=(uint8_t)(t/1000); out[3]=(uint8_t)(t%1000);
    out[4]=(uint8_t)((t/30)&127);
    if(cmd!=ERASE && cmd!=WRITE) out[4]|=128;
    out[5]=(uint8_t)(t/100); out[6]=(uint8_t)(t%100); out[7]=(uint8_t)(t/80);
    out[8]=(uint8_t)cmd; out[9]=(uint8_t)n;
    if(n) memcpy(out+10,data,n);
    out[62]=sum(out+8,54); out[63]=sum(out,62);
    return true;
}
static bool exchange(Bus *b,int op,const uint8_t *args,size_t n,uint8_t *dst,size_t size) {
    uint8_t f[REPORT],r[REPORT+1];
    if (!frame(f,millis(),op,args,n)) return fail(b,"Invalid command size.");
    if (!b->send(b,f)) return fail(b,"USB send failed. Check the connection.");
    if(op==ERASE || op==WRITE) {
        // No acknowledgement for these two reports. Reject unexpected replies.
        return b->next(b,r,100)==0 || fail(b,"Unexpected reply or USB error during programming.");
    }
    unsigned start=millis();
    do {
        unsigned elapsed=millis()-start;
        int len=elapsed<3000 ? b->next(b,r,3000-elapsed) : 0;
        if(len==0) return fail(b,"Cable response timed out.");
        if(len!=64 && !(len==65 && !r[0])) return fail(b,"Invalid USB report or cable removed.");
        const uint8_t *a=r+(len==65);
        if (a[0]!=255 || a[1]!=85 || sum(a+8,54)!=a[62] || sum(a,62)!=a[63])
            return fail(b,"USB report checksum or header failed.");
        if(a[8]==1) return fail(b,"The cable rejected a command.");
        size_t take=size>40 ? 40 : size;
        if(a[8]!=(op==PING || op==LOCK || op==UNLOCK ? ACK : op) ||
            a[9]<take || a[9]>52) return fail(b,"Unexpected reply type or length.");
        if(take){ memcpy(dst,a+10,take); dst+=take; size-=take; }
    } while(size);
    return true;
}
static bool simple(Bus *b,int op) { return exchange(b,op,NULL,0,NULL,0); }
static bool records(Bus *b,uint8_t *saved) {
    uint8_t check[REC];
    if (!simple(b,PING) || !exchange(b,BLOCK,setting,6,saved,REC) ||
        !exchange(b,DIRECT,setting,5,check,REC)) return false;
    return !memcmp(check,saved,REC) || fail(b,"The two independent settings reads disagree.");
}
static bool base_read(Bus *b, Snapshot *s) {
    *s=(Snapshot){.unit=b->unit};
    if(!b->unit || !exchange(b,DIRECT,version,5,&s->firmware,1)) return false;
    if(s->firmware!=0x11) return fail(b,"Unsupported firmware. Only PDC005 v1.1 is enabled.");
    if(!records(b,s->config)) return false;
    Profile tmp;
    s->kind=pdc_decode(s->config,&tmp);
    return true;
}
bool pdc_read(Bus *b, Snapshot *s) {
    if (!base_read(b,s) || !simple(b,PING) || !exchange(b,BLOCK,profiles,6,s->cache,CAPS)) return false;
    s->cache_ok=pdc_cache_valid(s->cache);
    return true;
}
static void stage(Bus *b,ProgramStage step){
    if(b->progress.notify)b->progress.notify(b->progress.context,step);
}
bool pdc_program(Bus *b,const Snapshot *expected,Profile target,Snapshot *after) {
    uint8_t desired[REC],page[REGION],data[5+REC];
    Snapshot actual;
    Profile echo;
    if(!expected || !expected->unit || expected->unit!=b->unit || expected->firmware!=0x11)
        return fail(b,"Cable changed. Read it again.");
    if(!pdc_encode(target,desired) || pdc_decode(desired,&echo)!=SAVED ||
       echo.mode!=target.mode || echo.mv!=target.mv || echo.ma!=target.ma ||
       echo.epr!=target.epr || echo.emark!=target.emark) return fail(b,"Invalid profile.");
    if(expected->kind==INVALID) return fail(b,"Unrecognised settings. Write blocked.");
    if(!memcmp(expected->config,desired,REC)) return fail(b,"These settings are already saved.");
    stage(b,STAGE_COMPARE);
    if(!base_read(b,&actual)) return false;
    if(actual.kind==INVALID || actual.kind!=expected->kind || memcmp(expected->config,actual.config,REC))
        return fail(b,"Settings changed since the last read. Read the cable again.");
    // Check the same 1 KiB span as the verified terminal script. Only the
    // known 12 bytes may be in use. Never erase a region with other data.
    if(!simple(b,PING) || !exchange(b,BLOCK,region,6,page,REGION)) return false;
    if(memcmp(page,expected->config,REC) || !filled(page+REC,REGION-REC,255))
        return fail(b,"Other data found in the settings area. Write blocked.");
    memcpy(data,setting,5); memcpy(data+5,desired,REC);
    if (!simple(b,PING)) return false;
    if(b->before_unlock && !b->before_unlock(b))
        return fail(b,"USB setup changed before unlock. Read the cable again.");
    stage(b,STAGE_UNLOCK);
    b->attempted=true;
    bool wrote=simple(b,UNLOCK);
    if(wrote){stage(b,STAGE_ERASE);wrote=exchange(b,ERASE,setting,4,NULL,0);}
    if(wrote){stage(b,STAGE_WRITE);wrote=exchange(b,WRITE,data,sizeof data,NULL,0);}
    if(wrote)stage(b,STAGE_LOCK);
    // Relock even when unlock/erase/write fails. Never auto-retry.
    bool locked=simple(b,LOCK);
    if(!wrote || !locked) return false;
    stage(b,STAGE_VERIFY);
    *after=*expected;
    if(!records(b,after->config)) return false;
    after->kind=pdc_decode(after->config,&echo);
    if(after->kind!=SAVED || memcmp(desired,after->config,REC))
        return fail(b,"Readback did not match. Settings are uncertain.");
    return true;
}
bool pdc_selftest(void) {
    static const uint8_t reference[]={0,1,0,0xe8,0x35,0,0,0,0,0,0,0xc3};
    uint8_t data[REC],f[REPORT];
    Profile p;
    return pdc_encode((Profile){0,1,0,13800,0},data) && !memcmp(reference,data,REC)
          && pdc_decode(data,&p)==SAVED && p.mv==13800 && p.emark
          && frame(f,0,BLOCK,setting,6) && f[62]==0x11 && f[63]==0xe5
          && frame(f,59999,LOCK,NULL,0) && f[62]==4 && f[63]==240;
}
