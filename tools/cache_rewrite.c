// SPDX-License-Identifier: MIT
// Host only. Turn the difference between the installed shared cache and
// pacstrip's copy of it into the table for drivers/coral_rewrite.h, then
// read the cache back through the kernel's function as the phone would.
//
//   cache_rewrite DISK FIRST PAGES DIRECTORY DERIVED HEADER RECEIPT [IMAGE...]
//
// DISK is the installed System disk. FIRST and PAGES place the APFS container
// on it. DIRECTORY holds the cache in that container, DERIVED holds
// pacstrip's output. Code of each IMAGE keeps its original instructions.
// Anything the kernel function cannot reproduce exactly is an error.
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <openssl/sha.h>
#include "apfs_lib.h"
// The generated rows fill 32 bytes without a terminator, as in the kernel.
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wunterminated-string-initialization"
#include "coral_index.h"
#include "../drivers/coral_rewrite.h"

#define PAGE 4096u
#define CHUNK CORAL_REWRITE_CHUNK
#define PREFIX "dyld_shared_cache_arm64e"
#define GROUPS (sizeof(coral_hashes)/32)
// A gap of clean code this long ends a run. The phone then skips it.
#define GAP 1024u
#define FILES 160u

struct extent { uint64_t logical,length,at; };
struct mapping { uint64_t address,size,offset; bool exec; };
struct cache {
    char name[96];
    uint64_t inode,size,limit,slots; // code limit, file offset of the first page hash
    unsigned pages,shift,extents,maps;
    struct extent *extent;
    struct mapping map[64];
    int derived;
    uint8_t (*hash)[32]; // hashes of changed pages only
    uint8_t *changed;
    uint64_t words,probe; // instructions changed, file offset of the first
    uint32_t was,now;
};
struct piece { uint64_t at; uint32_t bytes; const uint8_t *data; };

static struct cache cache[FILES];
static unsigned files;
static struct { uint64_t start,end; } keep[256];
static unsigned keeps;
static int disk;
static struct coral_code_run *runs;
static unsigned run_count,run_room;
static struct piece *pieces;
static unsigned piece_count,piece_room;
static uint64_t changed_words,kept_words,changed_pages;
static struct coral_rewrite_table table;

static void __attribute__((noreturn,format(printf,1,2))) die(const char *why,...)
{
    va_list ap;
    va_start(ap,why);
    fputs("cache_rewrite: ",stderr);
    vfprintf(stderr,why,ap);
    fputc('\n',stderr);
    va_end(ap);
    exit(1);
}

static void *room(size_t n)
{
    void *p=calloc(1,n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

static void load(int fd,uint64_t off,void *to,size_t len)
{
    for (uint8_t *p=to;len;) {
        ssize_t n=pread(fd,p,len,(off_t)off);
        if (n<=0) die("short read");
        p+=n; off+=(uint64_t)n; len-=(size_t)n;
    }
}

static uint32_t le32(const uint8_t *p) { uint32_t v; memcpy(&v,p,4); return v; }
static uint64_t le64(const uint8_t *p) { uint64_t v; memcpy(&v,p,8); return v; }
static uint32_t be32(const uint8_t *p) { return __builtin_bswap32(le32(p)); }

struct window { uint64_t first,size; };
static int window_read(void *ctx,uint64_t off,void *to,size_t len)
{
    struct window *w=ctx;
    if (off>w->size || len>w->size-off) return EIO;
    load(disk,w->first+off,to,len);
    return 0;
}

// Position of one file byte on the disk and the length of its extent there.
static uint64_t place(const struct cache *c,uint64_t off,uint64_t *left)
{
    unsigned lo=0,hi=c->extents;
    while (lo+1<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (c->extent[mid].logical<=off) lo=mid;
        else hi=mid;
    }
    const struct extent *e=&c->extent[lo];
    if (off<e->logical || off-e->logical>=e->length) die("%s: offset without an extent",c->name);
    *left=e->length-(off-e->logical);
    return e->at+(off-e->logical);
}

static void original(const struct cache *c,uint64_t off,void *to,size_t len)
{
    for (uint8_t *p=to;len;) {
        uint64_t left,at=place(c,off,&left);
        size_t n=len<left ? len : (size_t)left;
        load(disk,at,p,n);
        p+=n; off+=n; len-=n;
    }
}

// The same order as the driver: digest, rewrite, then use. Keep one group.
static uint8_t view_group[CHUNK];
static uint64_t view_tag,view_words;
static uint8_t *view_seen;
static void view(const struct cache *c,uint64_t off,void *to,size_t len)
{
    for (uint8_t *p=to;len;) {
        uint64_t left,at=place(c,off,&left),g=at/CHUNK;
        size_t n=len<left ? len : (size_t)left;
        if (n>CHUNK-at%CHUNK) n=CHUNK-at%CHUNK;
        if (view_tag!=g+1) {
            uint8_t sum[32],again[CHUNK];
            load(disk,g*CHUNK,view_group,CHUNK);
            SHA256(view_group,CHUNK,sum);
            if (g>=GROUPS || memcmp(sum,coral_hashes[g],32)) die("group %" PRIu64 " differs from the index",g);
            unsigned words=coral_rewrite_group(&table,(unsigned)g,view_group);
            memcpy(again,view_group,CHUNK);
            if (coral_rewrite_group(&table,(unsigned)g,again) || memcmp(again,view_group,CHUNK))
                die("group %" PRIu64 " changes twice",g);
            if (!view_seen[g]) view_words+=words;
            view_seen[g]=1;
            view_tag=g+1;
        }
        memcpy(p,view_group+at%CHUNK,n);
        p+=n; off+=n; len-=n;
    }
}

static bool ends(const char *s,const char *tail)
{
    size_t a=strlen(s),b=strlen(tail);
    return a>=b && !strcmp(s+a-b,tail);
}

static char **same_name;
static int same_count,same_seen;

static int list(void *ctx,const char *name,size_t len,uint64_t id,uint8_t type)
{
    (void)ctx;
    if (len<strlen(PREFIX) || memcmp(name,PREFIX,strlen(PREFIX))) return 0;
    if (files==FILES || len>=sizeof(cache->name)) die("too many cache files");
    struct cache *c=&cache[files];
    memset(c,0,sizeof(*c));
    memcpy(c->name,name,len);
    // pacstrip copies these unchanged. The symbols hold no loaded code.
    if (ends(c->name,".symbols") || ends(c->name,".atlas") || ends(c->name,".map")) return 0;
    // Compared in full by cache_rewrite.py: no code and no difference.
    for (int i=0;i<same_count;i++) if (!strcmp(c->name,same_name[i]+1)) { same_seen++; return 0; }
    if (type!=8) die("%s is not a file",c->name);
    c->inode=id;
    files++;
    return 0;
}

static void locate(struct cache *c,struct apfs_vol *vol,const struct window *w,const char *derived)
{
    struct apfs_inode ino;
    struct apfs_xattr xa;
    if (apfs_inode_get(vol,c->inode,&ino) || !ino.has_dstream || ino.is_sparse || !ino.size ||
        (ino.bsd_flags&0x20) || apfs_xattr_lookup(vol,c->inode,"com.apple.decmpfs",&xa)!=ENOENT)
        die("%s is not a plain uncompressed file",c->name);
    c->size=ino.size;
    for (uint64_t off=0;off<c->size;) {
        struct apfs_extent e;
        if (apfs_extent_at(vol,ino.private_id,off,&e) || e.logical!=off || !e.phys ||
            !e.length || e.length%PAGE || e.phys>w->size/PAGE || e.length>w->size-e.phys*PAGE)
            die("%s: unexpected extent at %" PRIu64,c->name,off);
        c->extent=realloc(c->extent,(c->extents+1)*sizeof(struct extent));
        if (!c->extent) die("out of memory");
        c->extent[c->extents++]=(struct extent){off,e.length,w->first+e.phys*PAGE};
        off+=e.length;
    }
    char path[1200];
    struct stat st;
    if (snprintf(path,sizeof(path),"%s/%s",derived,c->name)>=(int)sizeof(path)) die("path too long");
    c->derived=open(path,O_RDONLY|O_NOFOLLOW);
    if (c->derived<0 || fstat(c->derived,&st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size!=c->size)
        die("%s: pacstrip output is missing or has another size",c->name);
}

// The header and the single SHA-256 CodeDirectory of one cache file.
static void parse(struct cache *c)
{
    uint8_t h[0x200],e[32];
    if (c->size<sizeof(h)) die("%s is too small",c->name);
    original(c,0,h,sizeof(h));
    uint32_t at=le32(h+16);
    c->maps=le32(h+20);
    uint64_t sig=le64(h+40),size=le64(h+48);
    if (memcmp(h,"dyld_v1  arm64e\0",16) || !c->maps || c->maps>64 || at>c->size-64*32 ||
        sig>c->size || size>c->size-sig || size<64 || size>(256u<<20) || sig%PAGE) die("%s: unexpected header",c->name);
    for (unsigned i=0;i<c->maps;i++) {
        original(c,at+i*32u,e,32);
        c->map[i]=(struct mapping){le64(e),le64(e+8),le64(e+16),le32(e+28)&4};
        if (c->map[i].offset>c->size || c->map[i].size>c->size-c->map[i].offset ||
            ((c->map[i].offset|c->map[i].size)&(PAGE-1))) die("%s: unexpected mapping",c->name);
    }
    uint8_t *o=room(size),*d=room(size);
    original(c,sig,o,size);
    load(c->derived,sig,d,size);
    uint64_t cd=0;
    unsigned blobs=be32(o+8);
    if (be32(o)!=0xfade0cc0 || blobs>64 || 12+8ull*blobs>size) die("%s: unexpected signature",c->name);
    for (unsigned i=0;i<blobs;i++) {
        uint32_t off=be32(o+16+8*i);
        if (off>size-64) die("%s: unexpected signature",c->name);
        if (be32(o+off)!=0xfade0c02) continue;
        if (cd) die("%s has more than one CodeDirectory",c->name);
        cd=off;
    }
    const uint8_t *p=o+cd;
    c->shift=p[39];
    c->limit=be32(p+32);
    uint64_t length=be32(p+4);
    uint32_t version=be32(p+8),slots=be32(p+16);
    if (cd && version>=0x20300 && le64(p+56)) c->limit=__builtin_bswap64(le64(p+56));
    c->pages=be32(p+28);
    // Type 2 is a full SHA-256. A scatter list would move the page numbers.
    if (!cd || length>size-cd || p[36]!=32 || p[37]!=2 || c->shift<12 || c->shift>16 ||
        (version>=0x20100 && le32(p+44)) || c->limit!=sig || slots>length ||
        c->pages!=(c->limit+(1ull<<c->shift)-1)>>c->shift || c->pages*32ull>length-slots)
        die("%s: unsupported CodeDirectory",c->name);
    // Outside the page hashes pacstrip must not have touched the signature.
    uint64_t first=cd+slots,last=first+c->pages*32ull;
    if (memcmp(o,d,first) || memcmp(o+last,d+last,size-last)) die("%s: signature changed",c->name);
    c->slots=sig+first;
    c->hash=room(c->pages*32ull);
    c->changed=room(c->pages);
    free(o);
    free(d);
    for (uint64_t off=sig+size;off<c->size;) {
        uint8_t a[4096],b[4096];
        size_t n=c->size-off<4096 ? (size_t)(c->size-off) : 4096;
        original(c,off,a,n);
        load(c->derived,off,b,n);
        if (memcmp(a,b,n)) die("%s: bytes after the signature changed",c->name);
        off+=n;
    }
}

static void address(uint64_t at,void *to,size_t len)
{
    for (unsigned i=0;i<files;i++) for (unsigned k=0;k<cache[i].maps;k++) {
        const struct mapping *m=&cache[i].map[k];
        if (at<m->address || at-m->address>=m->size || len>m->size-(at-m->address)) continue;
        original(&cache[i],m->offset+(at-m->address),to,len);
        return;
    }
    die("address outside the cache");
}

// corecrypto hashes its own code in a required boot task. Keep all of the
// image's segments, so that check still sees the bytes it was built for.
static void keep_image(const char *want)
{
    uint64_t header=0;
    for (unsigned i=0;i<files;i++) {
        uint8_t h[0x200],e[32];
        char name[256];
        original(&cache[i],0,h,sizeof(h));
        if (le32(h+16)<0x98) continue;
        uint64_t at=le64(h+0x88),n=le64(h+0x90);
        if (at>cache[i].size || n>(cache[i].size-at)/32) die("%s: unexpected image list",cache[i].name);
        for (uint64_t k=0;k<n;k++) {
            original(&cache[i],at+k*32,e,32);
            uint64_t path=le32(e+28),len=strlen(want)+1;
            if (len>sizeof(name) || path>cache[i].size || len>cache[i].size-path) continue;
            original(&cache[i],path,name,len);
            if (memcmp(name,want,len)) continue;
            if (header && header!=le64(e+16)) die("%s is listed twice",want);
            header=le64(e+16);
        }
    }
    if (!header) die("%s is not in the cache",want);
    uint8_t mh[32];
    address(header,mh,sizeof(mh));
    uint32_t bytes=le32(mh+20);
    if (le32(mh)!=0xfeedfacf || bytes>65536) die("%s: unexpected Mach header",want);
    uint8_t *lc=room(bytes);
    address(header+32,lc,bytes);
    unsigned before=keeps;
    for (uint32_t off=0,i=0;i<le32(mh+16);i++) {
        if (off+8>bytes) die("%s: bad load command",want);
        uint32_t size=le32(lc+off+4);
        if (size<8 || size>bytes-off) die("%s: bad load command",want);
        if (le32(lc+off)==0x19 && size>=72 && le64(lc+off+32) && (le32(lc+off+60)&4)) {
            if (keeps==sizeof(keep)/sizeof(*keep)) die("too many images to keep");
            keep[keeps].start=le64(lc+off+24);
            keep[keeps].end=keep[keeps].start+le64(lc+off+32);
            keeps++;
        }
        off+=size;
    }
    free(lc);
    if (keeps==before) die("%s has no code",want);
}

static bool kept(const struct mapping *m,uint64_t off)
{
    uint64_t at=m->address+(off-m->offset);
    for (unsigned i=0;i<keeps;i++) if (at>=keep[i].start && at<keep[i].end) return true;
    return false;
}

static void add_run(uint64_t first,uint64_t last)
{
    if (last>UINT32_MAX) die("disk is too large");
    if (run_count==run_room) {
        run_room=run_room ? run_room*2 : 4096;
        runs=realloc(runs,run_room*sizeof(*runs));
        if (!runs) die("out of memory");
    }
    runs[run_count++]=(struct coral_code_run){(uint32_t)first,(uint32_t)(last-first+1)};
}

static void add_piece(uint64_t at,uint32_t bytes,const uint8_t *data)
{
    if (piece_count==piece_room) {
        piece_room=piece_room ? piece_room*2 : 1024;
        pieces=realloc(pieces,piece_room*sizeof(*pieces));
        if (!pieces) die("out of memory");
    }
    pieces[piece_count++]=(struct piece){at,bytes,data};
}

// A run holds only words for which the kernel's rule gives the wanted
// result, changed or not. A matching word that must stay ends the run.
static void scan(struct cache *c)
{
    const uint32_t size=1u<<c->shift;
    uint8_t *o=room(size),*d=room(size),*slots=room(c->pages*32ull),*copy=room(c->pages*32ull),sum[32];
    uint64_t next=0,first=0,last=0; // disk words
    bool open=false;
    original(c,c->slots,slots,c->pages*32ull);
    load(c->derived,c->slots,copy,c->pages*32ull);
    for (unsigned page=0;page<c->pages;page++) {
        uint64_t off=(uint64_t)page<<c->shift;
        uint32_t len=c->limit-off<size ? (uint32_t)(c->limit-off) : size;
        bool differs=false; // a kept word that pacstrip changed
        original(c,off,o,len);
        load(c->derived,off,d,len);
        SHA256(o,len,sum);
        if (memcmp(sum,slots+page*32ull,32)) die("%s: page %u fails its own signature",c->name,page);
        const struct mapping *m=NULL;
        for (unsigned i=0;i<c->maps;i++)
            if (off>=c->map[i].offset && off-c->map[i].offset<c->map[i].size) m=&c->map[i];
        if (!m || !m->exec || len%4 || len>m->size-(off-m->offset)) {
            if (memcmp(o,d,len)) die("%s: pacstrip changed data at %" PRIu64,c->name,off);
            if (open) add_run(first,last);
            open=false;
        } else for (uint32_t i=0;i<len;) {
            uint64_t left,at=place(c,off+i,&left);
            uint32_t stop=left<len-i ? i+(uint32_t)left : len;
            if (at%4) die("%s: unaligned extent",c->name);
            for (uint64_t w=at/4;i<stop;i+=4,w++) {
                uint32_t was=le32(o+i),got=le32(d+i),rule=coral_rewrite_word(was);
                if (got!=was) {
                    if (got!=rule) die("%s: %08x to %08x at %" PRIu64 " is not a known rewrite",c->name,was,got,off+i);
                    if (kept(m,off+i)) {
                        got=was;
                        differs=true;
                        kept_words++;
                    }
                }
                if (open && (w!=next || got!=rule)) {
                    add_run(first,last);
                    open=false;
                }
                next=w+1;
                if (got==was) continue;
                if (open && w-last>GAP) {
                    add_run(first,last);
                    open=false;
                }
                if (!open) first=w;
                open=true;
                last=w;
                if (!c->words++) {
                    c->probe=off+i;
                    c->was=was;
                    c->now=got;
                }
                changed_words++;
                c->changed[page]=1;
                memcpy(o+i,&got,4);
            }
        }
        if (c->changed[page]) {
            SHA256(o,len,c->hash[page]);
            changed_pages++;
        }
        const uint8_t *expected=c->changed[page] ? c->hash[page] : slots+page*32ull;
        if (!differs && memcmp(copy+page*32ull,expected,32)) die("%s: pacstrip hash of page %u",c->name,page);
    }
    if (open) add_run(first,last);
    for (unsigned page=0;page<c->pages;) {
        unsigned n=page;
        while (n<c->pages && c->changed[n]) n++;
        for (uint64_t off=c->slots+page*32ull,end=c->slots+n*32ull;off<end;) {
            uint64_t left,at=place(c,off,&left);
            uint32_t len=(uint32_t)(end-off<left ? end-off : left);
            add_piece(at,len,(const uint8_t *)c->hash+(off-c->slots));
            off+=len;
        }
        page=n+1;
    }
    free(o); free(d); free(slots); free(copy);
}

static int by_run(const void *a,const void *b)
{
    const struct coral_code_run *x=a,*y=b;
    return x->first<y->first ? -1 : x->first>y->first;
}
static int by_piece(const void *a,const void *b)
{
    const struct piece *x=a,*y=b;
    return x->at<y->at ? -1 : x->at>y->at;
}

// Read every cache file as XNU will. Each page must match the hash from the
// same view, and equal pacstrip's copy or, where kept, the original.
static void check(const struct cache *c)
{
    const uint32_t size=1u<<c->shift;
    uint8_t *v=room(size),*o=room(size),*d=room(size),*slots=room(c->pages*32ull),sum[32];
    view(c,c->slots,slots,c->pages*32ull);
    for (unsigned page=0;page<c->pages;page++) {
        uint64_t off=(uint64_t)page<<c->shift;
        uint32_t len=c->limit-off<size ? (uint32_t)(c->limit-off) : size;
        view(c,off,v,len);
        SHA256(v,len,sum);
        if (memcmp(sum,slots+page*32ull,32)) die("%s: page %u would fail on the phone",c->name,page);
        load(c->derived,off,d,len);
        if (!memcmp(v,d,len)) continue;
        original(c,off,o,len);
        const struct mapping *m=NULL;
        for (unsigned i=0;i<c->maps;i++)
            if (off>=c->map[i].offset && off-c->map[i].offset<c->map[i].size) m=&c->map[i];
        for (uint32_t i=0;i<len;i+=4)
            if (le32(v+i)!=le32(d+i) && (!m || !kept(m,off+i) || le32(v+i)!=le32(o+i)))
                die("%s: view differs at %" PRIu64,c->name,off+i);
    }
    // Header, signature and tail: only the page hashes may differ.
    for (uint64_t off=c->limit;off<c->size;) {
        uint32_t len=c->size-off<size ? (uint32_t)(c->size-off) : size;
        view(c,off,v,len);
        original(c,off,o,len);
        for (uint32_t i=0;i<len;i++)
            if (v[i]!=o[i] && (off+i<c->slots || (off+i-c->slots)/32>=c->pages ||
                              !c->changed[(off+i-c->slots)/32])) die("%s: signature view",c->name);
        off+=len;
    }
    free(v); free(o); free(d); free(slots);
}

static void write_header(const char *path,const uint8_t index[32])
{
    int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
    FILE *f=fd<0 ? NULL : fdopen(fd,"w");
    if (!f) die("cannot create %s",path);
    fputs("static const uint8_t coral_rewrite_index[32]={",f);
    for (unsigned i=0;i<32;i++) fprintf(f,"%u,",index[i]);
    fputs("};\nstatic const struct coral_code_run coral_code_runs[]={\n",f);
    for (unsigned i=0;i<table.runs;i++)
        fprintf(f,"{%u,%u},%s",table.code[i].first,table.code[i].count,i%6==5 ? "\n" : "");
    fputs("};\nstatic const struct coral_patch_run coral_patch_runs[]={\n",f);
    for (unsigned i=0;i<table.patches;i++)
        fprintf(f,"{%" PRIu64 "u,%u,%u},\n",table.patch[i].at,table.patch[i].bytes,table.patch[i].from);
    fputs("};\nstatic const unsigned char coral_patch_data[][32]={\n",f);
    for (unsigned i=0;i<table.bytes;i++)
        fprintf(f,"%s\\x%02x%s",i%32 ? "" : "\"",table.data[i],i%32==31 ? "\",\n" : "");
    fputs("};\n",f);
    if (fclose(f)) die("cannot write %s",path);
}

static uint32_t file_crc(const struct cache *c,void (*reader)(const struct cache *,uint64_t,void *,size_t))
{
    uint8_t buf[PAGE];
    uLong crc=crc32(0,NULL,0);
    for (uint64_t off=0;off<c->size;) {
        size_t n=c->size-off<PAGE ? (size_t)(c->size-off) : PAGE;
        reader(c,off,buf,n);
        crc=crc32(crc,buf,(uInt)n);
        off+=n;
    }
    return (uint32_t)crc;
}

int main(int argc,char **argv)
{
    if (argc<8) die("usage: DISK FIRST PAGES DIRECTORY DERIVED HEADER RECEIPT [IMAGE...] [=UNCHANGED...]");
    while (same_count<argc-8 && argv[argc-1-same_count][0]=='=') same_count++;
    same_name=argv+argc-same_count;
    disk=open(argv[1],O_RDONLY|O_NOFOLLOW);
    struct stat st;
    if (disk<0 || fstat(disk,&st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size!=GROUPS*CHUNK)
        die("the disk does not have the size of the index");
    struct window w={strtoull(argv[2],NULL,10)*PAGE,strtoull(argv[3],NULL,10)*PAGE};
    if (w.first>(uint64_t)st.st_size || !w.size || w.size>(uint64_t)st.st_size-w.first) die("container outside the disk");
    static struct apfs_nx nx;
    static struct apfs_vol vol;
    struct apfs_dev dev={.ctx=&w,.size=w.size,.read=window_read,.read_data=window_read};
    if (apfs_nx_open(&nx,&dev) || nx.block_size!=PAGE) die("cannot read the APFS container");
    uint64_t dir=0;
    bool found=false;
    for (unsigned i=0;i<APFS_NX_MAX_FILE_SYSTEMS;i++) {
        static struct apfs_vol v;
        uint64_t id;
        uint8_t type;
        if (!nx.fs_oid[i] || apfs_vol_open(&nx,i,&v) || apfs_path_lookup(&v,argv[4],&id,&type)) continue;
        if (found || type!=4) die("ambiguous cache directory");
        found=true;
        // A volume's trees point back into it, so open it in place.
        if (apfs_vol_open(&nx,i,&vol)) die("cannot reopen the volume");
        dir=id;
    }
    if (!found) die("no cache directory");
    if (apfs_readdir(&vol,dir,list,NULL) || !files) die("cannot list the cache");
    const struct cache *main_file=NULL;
    for (unsigned i=0;i<files;i++) {
        locate(&cache[i],&vol,&w,argv[5]);
        parse(&cache[i]);
        if (!strcmp(cache[i].name,PREFIX)) main_file=&cache[i];
    }
    if (!main_file) die("no main cache file");
    if (same_seen!=same_count) die("an unchanged file is not on the disk");
    for (int i=8;i<argc-same_count;i++) keep_image(argv[i]);
    const struct cache *probe=main_file;
    for (unsigned i=0;i<files;i++) {
        scan(&cache[i]);
        if (cache[i].words>probe->words) probe=&cache[i];
    }
    if (!changed_words) die("nothing to rewrite, expected pacstrip's output");

    qsort(runs,run_count,sizeof(*runs),by_run);
    qsort(pieces,piece_count,sizeof(*pieces),by_piece);
    struct coral_patch_run *patch=room(piece_count*sizeof(*patch));
    uint64_t total=0;
    for (unsigned i=0;i<piece_count;i++) total+=pieces[i].bytes;
    if (total!=changed_pages*32 || total>(64u<<20)) die("unexpected size of the hash list");
    uint8_t *data=room(total);
    for (unsigned i=0,at=0;i<piece_count;i++) {
        memcpy(data+at,pieces[i].data,pieces[i].bytes);
        patch[i]=(struct coral_patch_run){pieces[i].at,pieces[i].bytes,at};
        at+=pieces[i].bytes;
    }
    table=(struct coral_rewrite_table){runs,patch,data,run_count,piece_count,(unsigned)total};
    if (!coral_rewrite_valid(&table,(uint64_t)st.st_size)) die("the table fails the kernel's own check");
    view_seen=room(GROUPS);
    for (unsigned i=0;i<files;i++) check(&cache[i]);
    if (view_words!=changed_words) die("a group shared with another file would change");

    uint8_t index[32];
    SHA256((const uint8_t *)coral_hashes,sizeof(coral_hashes),index);
    write_header(argv[6],index);
    FILE *f=fopen(argv[7],"wx");
    if (!f) die("cannot create %s",argv[7]);
    fprintf(f,"{\"index\": \"");
    for (unsigned i=0;i<32;i++) fprintf(f,"%02x",index[i]);
    unsigned groups=0;
    for (size_t i=0;i<GROUPS;i++) groups+=view_seen[i];
    fprintf(f,"\", \"files\": %u, \"size\": %" PRIu64 ", \"original_crc\": %u, \"rewritten_crc\": %u, "
        "\"instructions\": %" PRIu64 ", \"kept\": %" PRIu64 ", \"runs\": %u, \"pages\": %" PRIu64 ", "
        "\"probe\": {\"file\": \"%s\", \"offset\": %" PRIu64 ", \"original\": %u, \"rewritten\": %u}}\n",
        files,main_file->size,file_crc(main_file,original),file_crc(main_file,view),
        changed_words,kept_words,run_count,changed_pages,probe->name,probe->probe,probe->was,probe->now);
    if (fclose(f)) die("cannot write %s",argv[7]);
    printf("%u cache files in %u groups, %" PRIu64 " instructions rewritten, %" PRIu64 " kept for the emulator\n",
           files,groups,changed_words,kept_words);
    printf("table: %u code runs, %u hash runs, %" PRIu64 " page hashes, %zu KiB in the kernel\n",run_count,piece_count,
           changed_pages,(run_count*sizeof(*runs)+piece_count*sizeof(*patch)+(size_t)total)/1024);
    return 0;
}
