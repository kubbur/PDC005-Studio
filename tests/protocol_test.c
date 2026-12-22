// Standalone test. No macOS imports, USB access or device required.
#include <assert.h>
#include "../src/protocol.c"
#include "vectors.h"
#include "../src/confirmation.h"

typedef struct {
    uint8_t page[1024],caps[51],fw,replies[30][65],log[40];
    unsigned issued,head,tail,unlocks,erases,writes,locks;
    bool prefixed,open,bad_direct,nonmatching_page,lose_write,extra;
    int drop_cmd,reject_cmd,corrupt_cmd,short_cmd,fail_send;
    bool wrong_id;
} Device;

static const Profile x2={0,1,0,13800,0};
static const uint8_t observed[12]={0,1,0,232,53,0,0,0,0,0,0,195};
static const Profile alternative={3,1,0,12000,3500};
static uint8_t total(const uint8_t *data,int first,int past) {
    int val=0;
    for(int i=first;i<past;i++)val+=data[i];
    return val&255;
}
static void init(Device *d) {
    memset(d,0,sizeof(*d));
    d->fw=0x11;
    memset(d->page,255,1024);
    const uint8_t anker[]={120,86,52,18,44,145,129,8,44,209,2,0,44,193,3,0,
        44,177,4,0,244,65,6,0,100,45,164,193};
    memcpy(d->caps,anker,sizeof anker);
    d->caps[48]=6;
    d->caps[50]=(uint8_t)(total(d->caps,0,50)+165);
}
static void reply(Device *d,int op,const uint8_t *src,unsigned len) {
    assert(d->tail<30 && len<=40);
    uint8_t *p=d->replies[d->tail++];
    memset(p,0,65);
    if(d->prefixed)*p++=d->wrong_id?3:0;
    p[0]=255; p[1]=85; p[8]=op; p[9]=(uint8_t)len;
    if(len)memcpy(p+10,src,len);
    p[62]=total(p,8,62); p[63]=total(p,0,62);
}
static bool fake_send(Bus *b,const uint8_t *f) {
    Device *d=b->ctx;
    assert(d->head==d->tail);
    d->head=d->tail=0;
    int cmd=f[8];
    assert(d->issued<sizeof d->log);
    d->log[d->issued++]=cmd;
    assert(f[0]==255 && f[1]==85);
    assert(total(f,8,62)==f[62] && total(f,0,62)==f[63]);
    assert((f[4]>>7)==(cmd!=8&&cmd!=9));
    for(int i=10+f[9];i<62;i++)assert(f[i]==0);
    if(cmd==4) d->locks++;
    if(cmd==d->fail_send)return false;
    if(cmd==d->drop_cmd)return true;
    if(cmd==d->reject_cmd){reply(d,1,NULL,0);return true;}
    const uint8_t *a=f+10;
    if(cmd==10||cmd==11) {
        assert(f[9]==(cmd==10?5:6));
        assert(a[0]==0&&a[2]==0&&a[3]==8);
        unsigned size=a[4]+(cmd==11?a[5]*256:0);
        const uint8_t *src=NULL;
        uint8_t temp[1024];
        if(a[1]==0x30){assert(cmd==10&&size==1);src=&d->fw;}
        else if(a[1]==0xe8){assert(cmd==11&&size==51);src=d->caps;}
        else{
            assert(a[1]==0xec&&(size==12||(cmd==11&&size==1024)));
            memcpy(temp,d->page,size); src=temp;
            if((cmd==10&&d->bad_direct)||(size==1024&&d->nonmatching_page))temp[0]^=1;
        }
        for(unsigned i=0;i<size;i+=40)reply(d,cmd,src+i,size-i<40?size-i:40);
    }else if(cmd==8){
        assert(d->open&&f[9]==4&&!memcmp(a,"\x00\xec\x00\x08",4));
        memset(d->page,255,1024);
        d->erases++;
        if(d->extra)reply(d,2,NULL,0);
    }else if(cmd==9){
        assert(d->open&&d->erases==1&&f[9]==17&&!memcmp(a,"\x00\xec\x00\x08\x0c",5));
        if(!d->lose_write)memcpy(d->page,a+5,12);
        d->writes++;
    }else{
        assert(!f[9]&&(cmd==3||cmd==4||cmd==5));
        if(cmd==5){d->unlocks++;d->open=true;}
        if(cmd==4)d->open=false;
        reply(d,2,NULL,0);
    }
    if(cmd==d->corrupt_cmd)d->replies[0][63]^=1;
    if(cmd==d->short_cmd) {
        uint8_t *p=d->replies[0];
        p[9]=0;p[62]=total(p,8,62);p[63]=total(p,0,62);
    }
    return true;
}
static int fake_next(Bus *b,uint8_t *data,unsigned timeout) {
    Device *d=b->ctx;assert(timeout>0);
    if(d->head==d->tail)return 0;
    memcpy(data,d->replies[d->head++],65);
    return d->prefixed?65:64;
}
static Bus make_bus(Device *d) {return (Bus){.ctx=d,.send=fake_send,.next=fake_next,.unit=17};}
static void track_step(void *context,ProgramStage stage) {
    unsigned *last=context;
    assert((unsigned)stage==*last+1);
    *last=stage;
}
static Snapshot readOK(Device *d) {
    Bus b=make_bus(d);Snapshot s;
    assert(pdc_read(&b,&s));
    assert(!b.attempted&&!b.error[0]);
    assert(d->issued==6&&!memcmp(d->log,"\x0a\x03\x0b\x0a\x03\x0b",6));
    assert(!d->unlocks&&!d->erases&&!d->writes);
    d->issued=0;
    return s;
}
static void blocked(Device *d,Snapshot s,Profile target) {
    Snapshot out;Bus b=make_bus(d);
    assert(!pdc_program(&b,&s,target,&out));
    assert(!b.attempted&&b.error[0]&&!d->unlocks&&!d->erases&&!d->writes);
}
int main(void) {
    assert(pdc_selftest());vectors();
    for(int i=0;i<32;i++) {
        const bool test=i&1,clicked=i&2,checked=i&4,held=i&8,live=i&16;
        ReviewResult r=review_result(test,clicked,checked,held,live);
        assert((r==REVIEW_APPROVED)==(i==30));
        assert((r==REVIEW_CANCELLED)==!clicked);
        assert((r==REVIEW_REJECTED)==(clicked&&(!checked||!held||(!live&&!test))));
        assert((r==REVIEW_TESTED)==(test&&clicked&&checked&&held));
    }
    puts("PASS  32 confirmation outcomes including test-only, cancel and missing consent");
    uint8_t raw[12]; Profile p={0};
    const Profile qmx[]={{0,0,0,9000,0},{0,0,0,12000,0}};
    const uint8_t qmx_data[][REC]={{0,0,0,0x28,0x23,0,0,0,0,0,0,0xf0},
                                   {0,0,0,0xe0,0x2e,0,0,0,0,0,0,0xb3}};
    for(int i=0;i<2;i++){
        assert(pdc_encode(qmx[i],raw)&&!memcmp(raw,qmx_data[i],REC));
        assert(pdc_decode(raw,&p)==SAVED&&p.mv==qmx[i].mv&&!p.ma&&!p.mode&&!p.emark&&!p.epr);
    }
    puts("PASS  QMX 9 V and 12 V records, automatic current and no extended range");
    assert(pdc_encode(x2,raw)&&!memcmp(raw,observed,12));
    for(unsigned i=0;i<12;i++){raw[i]^=1;assert(pdc_decode(raw,&p)==INVALID);raw[i]^=1;}
    raw[8]=1;raw[11]++;assert(pdc_decode(raw,&p)==INVALID);
    Profile invalid[]={{4,1,0,12000,0},{0,2,0,12000,0},{0,1,2,13800,0},
        {0,1,0,0,0},{0,1,0,4999,0},{0,1,0,13810,0},{0,1,1,28020,0},{0,1,1,20020,0},
        {2,1,0,13800,0},{0,1,0,28000,0},{0,0,1,12000,0},{1,0,0,15000,3050},
        {1,1,0,13800,0},{1,1,0,13800,1001},{1,1,0,13800,5050},{0,1,0,12000,50}};
    for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++)assert(!pdc_encode(invalid[i],raw));
    int count=0;
    for(int mv=5000;mv<=28000;mv+=20)
     for(int ma=0;ma<=5000;ma+=50)
      for(int fixed=0;fixed<=1;fixed++){
        Profile t={fixed*2+(ma>0),1,mv>20000,mv,ma};
        if(!pdc_encode(t,raw))continue;
        assert(pdc_decode(raw,&p)==SAVED&&p.mode==t.mode&&p.mv==mv&&p.ma==ma&&p.emark==1&&p.epr==t.epr);
        count++;
      }
    assert(count==(751+80+6)*101);
    Device d; Snapshot s,out;Bus b;
    for(int i=0;i<2;i++){
        init(&d);d.prefixed=i;
        s=readOK(&d);assert(s.kind==BLANK&&s.firmware==17&&s.cache_ok);
        b=make_bus(&d);
        assert(pdc_program(&b,&s,x2,&out));
        assert(d.issued==14&&!memcmp(d.log,"\x0a\x03\x0b\x0a\x03\x0b\x03\x05\x08\x09\x04\x03\x0b\x0a",14));
        assert(out.kind==SAVED&&b.attempted&&!memcmp(out.config,observed,12));
        assert(!d.open&&d.locks==1&&d.erases==1&&d.writes==1);
        uint8_t page[1024];memcpy(page,d.page,1024);init(&d);memcpy(d.page,page,1024);
        s=readOK(&d);assert(s.kind==SAVED&&!memcmp(s.config,out.config,12));
        blocked(&d,s,x2);
        b=make_bus(&d);assert(pdc_program(&b,&s,alternative,&out));
        assert(pdc_decode(out.config,&p)==SAVED&&p.ma==3500&&p.mv==12000&&p.mode==3);
    }
    // Regression for a 13.80 V saved profile, changing only the current.
    init(&d);memcpy(d.page,observed,REC);s=readOK(&d);b=make_bus(&d);
    const Profile explicit5={1,1,0,13800,5000};
    const uint8_t saved5[REC]={1,1,0,0xe8,0x35,0x88,0x13,0,0,0,0,0x5f};
    assert(pdc_program(&b,&s,explicit5,&out));
    assert(d.erases==1&&d.writes==1&&d.locks==1&&!memcmp(out.config,saved5,REC));
    init(&d);memcpy(d.page,saved5,REC);s=readOK(&d);
    assert(pdc_decode(s.config,&p)==SAVED && p.ma==5000 && p.mv==13800);
    blocked(&d,s,explicit5);b=make_bus(&d);
    assert(pdc_program(&b,&s,x2,&out)&&!memcmp(out.config,observed,REC));
    puts("PASS  13.80 V automatic to 5.00 A request, reread, duplicate prevention and return to automatic");
    init(&d);s=readOK(&d);s.unit=18;blocked(&d,s,x2);
    init(&d);s=readOK(&d);d.fw=18;blocked(&d,s,x2);
    init(&d);s=readOK(&d);d.bad_direct=true;blocked(&d,s,x2);
    init(&d);s=readOK(&d);d.nonmatching_page=true;blocked(&d,s,x2);
    init(&d);s=readOK(&d);d.page[1023]=0;blocked(&d,s,x2);
    init(&d);s=readOK(&d);memcpy(d.page,observed,12);blocked(&d,s,alternative);
    init(&d);d.page[0]=4;s=readOK(&d);assert(s.kind==INVALID);blocked(&d,s,x2);
    init(&d);s=readOK(&d);blocked(&d,s,invalid[0]);
    init(&d);d.caps[50]^=1;s=readOK(&d);assert(!s.cache_ok);
    init(&d);d.caps[48]=8;d.caps[50]+=2;assert(!pdc_cache_valid(d.caps));
    init(&d);memset(d.caps,255,51);assert(!pdc_cache_valid(d.caps));
    for(int i=0;i<6;i++){
        init(&d);b=make_bus(&d);
        if(i==0)d.reject_cmd=3;
        if(i==1)d.short_cmd=11;
        if(i==2)d.drop_cmd=10;
        if(i==3)d.corrupt_cmd=10;
        if(i==4)d.prefixed=d.wrong_id=true;
        if(i==5)d.fw=0x12;
        assert(!pdc_read(&b,&out)&&b.error[0]&&!b.attempted);
    }
    const ProgramStage failure_stage[]={STAGE_UNLOCK,STAGE_UNLOCK,STAGE_ERASE,STAGE_ERASE,
                                        STAGE_WRITE,STAGE_LOCK,STAGE_VERIFY};
    for(int i=0;i<7;i++){
        init(&d);s=readOK(&d);b=make_bus(&d);
        // The transport supplies the connection event before pdc_program.
        unsigned last=STAGE_CONNECT;
        b.progress=(Progress){track_step,&last};
        if(i==0)d.fail_send=5;
        if(i==1)d.reject_cmd=5;
        if(i==2)d.fail_send=8;
        if(i==3)d.extra=true;
        if(i==4)d.fail_send=9;
        if(i==5)d.drop_cmd=4;
        if(i==6)d.lose_write=true;
        assert(!pdc_program(&b,&s,x2,&out));
        assert(last==failure_stage[i]);
        assert(b.attempted&&b.error[0]&&d.locks==1&&d.writes<=1&&d.erases<=1);
        if(i<5)assert(!d.writes);
        if(i!=5)assert(!d.open);
    }
    puts("PASS  Each of seven programming faults stopped progress at the correct stage");
    printf("PASS  %d profile round trips, reference frames, blank and saved writes, failure handling\n",count);
    return 0;
}
