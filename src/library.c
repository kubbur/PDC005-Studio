#include "library.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static int open_folder(const char *home,bool create){
    if(!home||home[0]!='/'){errno=EINVAL;return -1;}
    int fd=open(home,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(fd<0)return -1;
    const char *names[]={"Library","Application Support","PDC005 Studio"};
    for(unsigned i=0;i<3;i++){
        if(create && mkdirat(fd,names[i],0700)<0 && errno!=EEXIST){
            int code=errno;close(fd);errno=code;return -1;
        }
        int next=openat(fd,names[i],O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        int code=errno;close(fd);fd=next;
        if(fd<0){errno=code;return -1;}
    }
    return fd;
}
static BookResult read_file(ProfileBook *b,int f){
    b->ready=false;b->size=0;b->data[0]=0;
    struct stat st;
    if(fstat(f,&st)<0||!S_ISREG(st.st_mode)||st.st_size<=0||st.st_size>BOOK_LIMIT){
        close(f);return BOOK_FORMAT;
    }
    while(b->size<BOOK_LIMIT+1u){
        ssize_t n=read(f,b->data+b->size,BOOK_LIMIT+1u-b->size);
        if(n<0&&errno==EINTR)continue;
        if(n<0){close(f);return BOOK_IO;}
        if(!n)break;
        b->size+=(size_t)n;
    }
    close(f);
    if(b->size!=(size_t)st.st_size||!b->size||b->size>BOOK_LIMIT||memchr(b->data,0,b->size))return BOOK_FORMAT;
    b->data[b->size]=0;b->ready=true;
    return BOOK_OK;
}
static BookResult read_at(ProfileBook *b,int dir){
    b->ready=false;b->size=0;b->data[0]=0;
    int f=openat(dir,"profiles.json",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if(f<0){if(errno!=ENOENT)return BOOK_IO;b->ready=true;return BOOK_OK;}
    return read_file(b,f);
}
BookResult book_load(ProfileBook *b,const char *home){
    b->ready=false;b->size=0;b->data[0]=0;
    int d=open_folder(home,false);
    if(d<0){if(errno!=ENOENT)return BOOK_IO;b->ready=true;return BOOK_OK;}
    BookResult r=read_at(b,d);close(d);return r;
}
static int digit(char c){
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return 10+c-'a';
    return -1;
}
void book_hex(const ProfileBook *b,char *hex){
    const char *digits="0123456789abcdef";
    size_t sz=b->ready?b->size:0;
    for(size_t i=0;i<sz;i++){
        unsigned char v=(unsigned char)b->data[i];
        hex[2*i]=digits[v>>4];hex[2*i+1]=digits[v&15];
    }
    hex[2*sz]=0;
}
static bool atomic_file(int dir,const char *name,const char *data,size_t size){
    char temporary[80];
    snprintf(temporary,sizeof temporary,".save-%ld-%08x",(long)getpid(),arc4random());
    int f=openat(dir,temporary,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if(f<0)return false;
    size_t done=0;
    while(done<size){
        ssize_t n=write(f,data+done,size-done);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)break;
        done+=(size_t)n;
    }
    bool ok=done==size && fsync(f)==0;
    if(close(f)!=0)ok=false;
    if(ok && renameat(dir,temporary,dir,name)==0)return true;
    // Only a private, uncommitted temporary file created above can reach here.
    unlinkat(dir,temporary,0);
    return false;
}
static BookResult decode_text(ProfileBook *out,const char *hex){
    out->ready=false;out->size=0;
    if(!hex)return BOOK_FORMAT;
    size_t len=strnlen(hex,BOOK_LIMIT*2u+1u);
    if(len<4||len%2||len>BOOK_LIMIT*2u)return BOOK_FORMAT;
    size_t n=len/2;
    for(size_t i=0;i<n;i++){
        int a=digit(hex[2*i]),c=digit(hex[2*i+1]);
        if(a<0||c<0||!(a|c))return BOOK_FORMAT;
        out->data[i]=(char)((a<<4)|c);
    }
    out->data[n]=0;
    if(out->data[0]!='{'||out->data[n-1]!='}')return BOOK_FORMAT;
    out->size=n;out->ready=true;
    return BOOK_OK;
}
BookResult book_save(ProfileBook *b,const char *home,const char *hex){
    if(!b->ready||!hex)return BOOK_FORMAT;
    ProfileBook *decoded=malloc(sizeof *decoded);
    ProfileBook *check=malloc(sizeof *check);
    int d=-1,lock=-1;
    BookResult r=BOOK_IO;
    if(!decoded||!check)goto end;
    if(decode_text(decoded,hex)!=BOOK_OK){r=BOOK_FORMAT;goto end;}
    const char *next=decoded->data;
    size_t n=decoded->size;
    d=open_folder(home,true);if(d<0)goto end;
    lock=openat(d,".library.lock",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB))goto end;
    if(read_at(check,d)!=BOOK_OK||check->size!=b->size||memcmp(b->data,check->data,b->size)){
        r=BOOK_CONFLICT;goto end;
    }
    if(b->size==n&&!memcmp(next,b->data,n)){r=BOOK_OK;goto end;}
    if(b->size&&!atomic_file(d,"profiles.previous.json",b->data,b->size))goto end;
    if(!atomic_file(d,"profiles.json",next,n))goto end;
    if(read_at(check,d)!=BOOK_OK||check->size!=n||memcmp(check->data,next,n)){
        b->ready=false;goto end;
    }
    memcpy(b->data,check->data,n+1);b->size=n;r=BOOK_OK;
end:
    if(lock>=0)close(lock);
    if(d>=0)close(d);
    free(decoded);free(check);return r;
}

static bool json_path(const char *path){
    if(!path||path[0]!='/')return false;
    const char *ext=strrchr(path,'.');
    return ext&&!strcasecmp(ext,".json");
}
BookResult share_read(ProfileBook *preview,const char *path){
    preview->ready=false;preview->size=0;preview->data[0]=0;
    if(!json_path(path))return BOOK_FORMAT;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return BOOK_IO;
    return read_file(preview,fd);
}
BookResult share_write(const char *path,const char *hex){
    if(!json_path(path))return BOOK_FORMAT;
    ProfileBook *doc=malloc(sizeof *doc),*check=malloc(sizeof *check);
    BookResult result=BOOK_IO;
    static const char prefix[]="{\"format\":\"PDC005-Studio\",\"version\":1,\"items\":[{";
    if(!doc||!check)goto finish;
    if(decode_text(doc,hex)!=BOOK_OK||strncmp(doc->data,prefix,sizeof prefix-1)){
        result=BOOK_FORMAT;goto finish;
    }
    // Create a new document only, never replace the library or an old export.
    int f=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(f<0){if(errno==EEXIST)result=BOOK_CONFLICT;goto finish;}
    size_t count=0;
    while(count<doc->size){
        ssize_t n=write(f,doc->data+count,doc->size-count);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)break;
        count+=(size_t)n;
    }
    bool ok=count==doc->size&&fsync(f)==0;
    if(close(f)!=0)ok=false;
    if(ok && share_read(check,path)==BOOK_OK && check->size==doc->size &&
       !memcmp(check->data,doc->data,doc->size))result=BOOK_OK;
finish:
    free(doc);free(check);return result;
}
