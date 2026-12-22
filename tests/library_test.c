// Runs only inside the fresh temporary test directory supplied on the command line.
#include "../src/library.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
static const char first[]="{\"version\":1,\"items\":[{\"name\":\"Desk – Þór ⚡\",\"note\":\"USB-C\",\"p\":{\"mv\":12000,\"ma\":0,\"fixed\":true,\"manual\":false,\"emark\":false,\"epr\":false}}]}";
static const char empty[]="{\"version\":1,\"items\":[]}";
static const char shared[]="{\"format\":\"PDC005-Studio\",\"version\":1,\"items\":[{\"name\":\"Desk – Þór ⚡\",\"note\":\"USB-C\",\"p\":{\"mv\":12000,\"ma\":0,\"fixed\":true,\"manual\":false,\"emark\":false,\"epr\":false}}]}";
static ProfileBook book,stale,encoding;
static char hex[BOOK_LIMIT*2+1];
static char *encode(const char *s){
    strcpy(encoding.data,s);
    encoding.size=strlen(s);encoding.ready=true;
    book_hex(&encoding,hex);
    return hex;
}
int main(int argc,char **argv){
    assert(argc==3 && argv[1][0]=='/');
    const char *home=argv[1];
    char file[4096],backup[4096];
    snprintf(file,sizeof file,"%s/Library/Application Support/PDC005 Studio/profiles.json",home);
    snprintf(backup,sizeof backup,"%s/Library/Application Support/PDC005 Studio/profiles.previous.json",home);
    if(!strcmp(argv[2],"create")){
        assert(book_load(&book,home)==BOOK_OK && book.ready && book.size==0 && access(file,F_OK)!=0);
        assert(book_save(&book,home,"0000")==BOOK_FORMAT && book_save(&book,home,"zz")==BOOK_FORMAT);
        assert(book_save(&book,home,encode(first))==BOOK_OK);
        assert(!strcmp(book.data,first));
        struct stat st;
        assert(!stat(file,&st) && (st.st_mode & 0777)==0600);
        puts("PASS  New local profile, UTF-8 round trip and private file permissions");
    }else if(!strcmp(argv[2],"reload")){
        assert(book_load(&book,home)==BOOK_OK && !strcmp(book.data,first));
        assert(book_load(&stale,home)==BOOK_OK);
        assert(book_save(&book,home,encode(empty))==BOOK_OK);
        assert(book_save(&stale,home,encode(first))==BOOK_CONFLICT);
        FILE *f=fopen(backup,"rb");assert(f);
        char b[512]={0};assert(fread(b,1,sizeof b,f)==strlen(first));fclose(f);
        assert(!strcmp(first,b));
        assert(book_load(&book,home)==BOOK_OK && !strcmp(book.data,empty));
        puts("PASS  Fresh process, previous version, stale copy conflict and deletion");
    }else if(!strcmp(argv[2],"exchange")){
        char path[4096],linked[4096],large[4096],zero[4096];
        snprintf(path,sizeof path,"%s/Test – Þór ⚡.json",home);
        snprintf(linked,sizeof linked,"%s/linked.json",home);
        snprintf(large,sizeof large,"%s/large.json",home);
        snprintf(zero,sizeof zero,"%s/empty.json",home);
        assert(book_load(&book,home)==BOOK_OK&&!strcmp(book.data,empty));
        assert(share_write(path,encode(empty))==BOOK_FORMAT&&access(path,F_OK)!=0);
        assert(share_write(path,"1f00")==BOOK_FORMAT&&access(path,F_OK)!=0);
        assert(share_write("relative.json",encode(shared))==BOOK_FORMAT);
        assert(share_write(home,encode(shared))==BOOK_FORMAT);
        assert(share_write(path,encode(shared))==BOOK_OK);
        assert(share_write(path,encode(shared))==BOOK_CONFLICT);
        assert(share_write(file,encode(shared))==BOOK_CONFLICT);
        assert(share_read(&stale,path)==BOOK_OK&&stale.ready&&!strcmp(stale.data,shared));
        assert(stale.size==strlen(shared)&&!strcmp(book.data,empty));
        assert(!symlink(path,linked));
        assert(share_read(&stale,linked)!=BOOK_OK&&!stale.ready);
        assert(share_write(linked,encode(shared))!=BOOK_OK);
        FILE *f=fopen(large,"wb");assert(f);
        for(size_t n=0;n<=BOOK_LIMIT;n++)assert(fputc('a',f)!=EOF);
        assert(fclose(f)==0);
        assert(share_read(&stale,large)==BOOK_FORMAT&&!stale.ready);
        f=fopen(zero,"wb");assert(f);assert(fclose(f)==0);
        assert(share_read(&stale,zero)==BOOK_FORMAT&&!stale.ready);
        assert(book_load(&book,home)==BOOK_OK&&!strcmp(book.data,empty));
        puts("PASS  Profile exchange, no overwrite, no automatic merge, size bounds and symlink rejection");
    }else{
        assert(!strcmp(argv[2],"corruption"));
        assert(book_load(&book,home)==BOOK_OK && !strcmp(book.data,empty));
        FILE *f=fopen(file,"ab");assert(f);fputc(0,f);fclose(f);
        assert(book_save(&book,home,encode(first))==BOOK_CONFLICT);
        assert(book_load(&book,home)==BOOK_FORMAT && !book.ready);
        assert(book_save(&book,home,encode(first))==BOOK_FORMAT);
        puts("PASS  Damaged file protected from replacement");
    }
    return 0;
}
