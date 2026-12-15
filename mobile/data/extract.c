/* Read a signed APK's retail.nbp. The installer never interprets guest data.
 * Host tests read the same byte stream through stdio. */
#include "extract.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <android/asset_manager_jni.h>
typedef AAsset Stream;
#else
typedef FILE Stream;
#endif

enum { HEAD = 56, ROW = 14, PATH_CAP = 241, CHUNK = 65536,
       MAX_COUNT = 4096, MAX_FILE = 64 << 20, MAX_TOTAL = 768 << 20 };
#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
typedef struct {
    uint32_t packed, size, crc;
    char path[PATH_CAP];
} Entry;

static uint32_t u16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p+2) << 16; }

static int full_read(Stream *s, uint8_t *buf, size_t n) {
    while (n) {
#ifdef __ANDROID__
        int nr = AAsset_read(s, buf, n);
#else
        int nr = (int)fread(buf, 1, n, s);
#endif
        if (nr <= 0 || (size_t)nr > n) return -1;
        buf += nr; n -= nr;
    }
    return 0;
}

static int valid_path(const uint8_t *p, size_t n) {
    if (!n || n >= PATH_CAP) return 0;
    size_t component = 0;
    for (size_t i=0; i<n; ++i) {
        unsigned c = p[i];
        if (c=='/') {
            if (!component || p[i-1]=='.' || p[i-1]==' ') return 0;
            component = 0;
            continue;
        }
        if (!component && (c=='.' || c==' ')) return 0;
        if (!(c>='a' && c<='z') && !(c>='A' && c<='Z') && !(c>='0' && c<='9')
            && c!='.' && c!='_' && c!='-' && c!=' ') return 0;
        if (++component > 96) return 0;
    }
    return component && p[n-1]!='.' && p[n-1]!=' ';
}

/* The table is sorted, each entry describes a complete standalone zlib
 * stream. All sizes and the full table are checked before touching storage. */
static int parse(Entry *e, uint32_t count, const uint8_t *p, size_t n,
                 uint32_t expected, uint64_t bytes) {
    uint64_t total=0, packed=0;
    for (uint32_t i=0; i<count; ++i, ++e) {
        if (n < ROW) return -1;
        size_t len = u16(p);
        e->packed = u32(p+2); e->size = u32(p+6); e->crc = u32(p+10);
        p += ROW; n -= ROW;
        if (len>n || !valid_path(p,len) || e->size>MAX_FILE ||
            !e->packed || e->packed>compressBound(e->size)) return -1;
        memcpy(e->path, p, len); e->path[len]=0;
        if (i && strcmp(e[-1].path,e->path)>=0) return -1;
        p += len; n -= len;
        total += e->size; packed += e->packed;
    }
    return n || total != expected || packed != bytes ? -1 : 0;
}

/* No path component can be followed through a symlink. During installation
 * each output file must be created exclusively in the fresh staging tree. */
static int entry_fd(int root, const char *path, int create) {
    char local[PATH_CAP], *part=local, *q;
    strcpy(local,path);
    int d = dup(root);
    if (d<0) return -1;
    while ((q=strchr(part,'/'))!=NULL) {
        *q=0;
        if (create && mkdirat(d,part,0700) && errno!=EEXIST) { close(d); return -1; }
        int next = openat(d,part,DIR_FLAGS);
        close(d);
        if (next<0) return -1;
        d=next; part=q+1;
    }
    int flags = create ? O_WRONLY|O_CREAT|O_EXCL : O_RDONLY|O_NONBLOCK;
    int fd = openat(d,part,flags|O_CLOEXEC|O_NOFOLLOW,0600);
    close(d);
    return fd;
}

static int verify_file(int fd, const Entry *e, uint8_t *buf) {
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size!=e->size || st.st_nlink!=1) return -1;
    uint32_t crc=0, left=e->size;
    while (left) {
        ssize_t n=read(fd,buf,left>CHUNK?CHUNK:left);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return -1;
        crc=(uint32_t)crc32(crc,buf,(uInt)n);
        left-=(uint32_t)n;
    }
    return crc==e->crc ? 0 : -1;
}

static int unpack_file(Stream *s, int fd, const Entry *e, uint8_t *buf) {
    uint8_t *out=buf+CHUNK;
    uint32_t crc=0, left=e->packed;
    z_stream z={0};
    if (inflateInit(&z)!=Z_OK) return -1;
    int ok=-1;
    for (;;) {
        if (!z.avail_in && left) {
            z.avail_in=left>CHUNK?CHUNK:left;
            if (full_read(s,buf,z.avail_in)) break;
            z.next_in=buf;
            left-=z.avail_in;
        }
        z.next_out=out; z.avail_out=CHUNK;
        int state=inflate(&z,Z_NO_FLUSH);
        if ((state!=Z_OK && state!=Z_STREAM_END) || z.total_out>e->size) break;
        uInt n=CHUNK-z.avail_out;
        crc=(uint32_t)crc32(crc,out,n);
        for (uInt at=0; at<n;) {
            ssize_t w=write(fd,out+at,n-at);
            if (w<0 && errno==EINTR) continue;
            if (w<=0) goto done;
            at+=(uInt)w;
        }
        if (state==Z_STREAM_END) {
            if (!z.avail_in && !left && z.total_out==e->size && crc==e->crc) ok=0;
            break;
        }
    }
done:
    inflateEnd(&z);
    return ok;
}

static int process_tree(Stream *s, int d, const Entry *rows, uint32_t count, uint8_t *buf) {
    for (uint32_t i=0; i<count; ++i) {
        const Entry *e=&rows[i];
        int fd=entry_fd(d,e->path,s!=NULL);
        if (fd<0) return -1;
        int err=s?unpack_file(s,fd,e,buf):verify_file(fd,e,buf);
        if (close(fd) || err) return -1;
    }
    return 0;
}

/* Called only on our own unpublished install trees under a locked, private
 * directory. Do not traverse links even if an earlier run was interrupted. */
static int clear_stage(int parent, const char *name, unsigned depth) {
    if (depth>128) return -1;
    int fd=openat(parent,name,DIR_FLAGS);
    if (fd<0) return errno==ENOENT ? 0 : -1;
    DIR *dir=fdopendir(fd);
    if (!dir) { close(fd); return -1; }
    int bad=0;
    struct dirent *node;
    while (!bad && (node=readdir(dir))) {
        const char *part=node->d_name;
        if (!strcmp(part,".") || !strcmp(part,"..")) continue;
        struct stat st;
        if (fstatat(fd,part,&st,AT_SYMLINK_NOFOLLOW)) { bad=1; break; }
        bad=S_ISDIR(st.st_mode)?clear_stage(fd,part,depth+1):unlinkat(fd,part,0);
    }
    closedir(dir);
    return bad ? -1 : unlinkat(parent,name,AT_REMOVEDIR);
}

static int install(Stream *s, int64_t bytes, const char *base, char *root, size_t length) {
    if (!base || base[0]!='/' || !root || !length) return -1;
    root[0]=0;
    uint8_t h[HEAD];
    if (bytes<HEAD || full_read(s,h,HEAD) || memcmp(h,"NBPK002\0",8)) return -2;
    uint32_t count=u32(h+8), raw=u32(h+12), n=u32(h+16), crc=u32(h+20);
    if (!count || count>MAX_COUNT || raw>MAX_TOTAL || n<count*ROW ||
        n>count*(ROW+PATH_CAP-1) || n>bytes-HEAD) return -2;
    uint8_t *toc=malloc(n), *buf=malloc(2*CHUNK);
    Entry *rows=calloc(count,sizeof *rows);
    int basefd=-1, lock=-1, dir=-1, rc=-3;
    const char *stage=".nb-retail.install";
    if (!toc || !rows || !buf || full_read(s,toc,n) || crc32(0,toc,n)!=crc ||
        parse(rows,count,toc,n,raw,(uint64_t)(bytes-HEAD-n))) goto done;
    basefd=open(base,DIR_FLAGS);
    if (basefd<0) { rc=-4; goto done; }
    lock=openat(basefd,".nb-retail.lock",O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if (lock<0 || flock(lock,LOCK_EX)) { rc=-4; goto done; }
    char name[96], id[65];
    for (int i=0;i<32;i++) snprintf(id+2*i,3,"%02x",h[24+i]);
    /* A damaged cache is never published over. Install a fresh generation
     * beside it. Separate save directories are never examined or removed. */
    rc=-5;
    for (int attempt=0;attempt<16;attempt++) {
        snprintf(name,sizeof name,"retail-%s-%08x-%d",id,crc,attempt);
        if (strlen(base)+strlen(name)+2 > length) goto done;
        dir=openat(basefd,name,DIR_FLAGS);
        if (dir>=0) {
            if (process_tree(NULL,dir,rows,count,buf)==0) { rc=0; break; }
            close(dir); dir=-1; continue;
        }
        if (errno!=ENOENT) goto done;
        rc=-6;
        if (clear_stage(basefd,stage,0) || mkdirat(basefd,stage,0700)) goto done;
        dir=openat(basefd,stage,DIR_FLAGS);
        if (dir<0) goto done;
        if (process_tree(s,dir,rows,count,buf) || renameat(basefd,stage,basefd,name)) {
            close(dir); dir=-1;
            clear_stage(basefd,stage,0);
            rc=-7; goto done;
        }
        rc=0; break;
    }
    if (rc==0) snprintf(root,length,"%s/%s",base,name);
done:
    if (dir>=0) close(dir);
    if (lock>=0) close(lock);
    if (basefd>=0) close(basefd);
    free(rows); free(buf); free(toc);
    return rc;
}

#ifdef __ANDROID__
int nb_extract(const char *base, char *root, size_t length) {
    JNIEnv *env=SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env,8)<0) return -8;
    int rc=-8;
    jobject activity=SDL_GetAndroidActivity();
    if (!activity || (*env)->ExceptionCheck(env)) goto out;
    jclass cls=(*env)->GetObjectClass(env,activity);
    if (!cls) goto out;
    jmethodID method=(*env)->GetMethodID(env,cls,"getAssets","()Landroid/content/res/AssetManager;");
    if (!method) goto out;
    jobject assets=(*env)->CallObjectMethod(env,activity,method);
    if ((*env)->ExceptionCheck(env) || !assets) goto out;
    AAssetManager *manager=AAssetManager_fromJava(env,assets);
    if (!manager) goto out;
    AAsset *s=AAssetManager_open(manager,"retail.nbp",AASSET_MODE_STREAMING);
    if (!s) { rc=-9; goto out; }
    rc=install(s,AAsset_getLength64(s),base,root,length);
    AAsset_close(s);
out:
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env,NULL);
    return rc;
}
#else
int nb_extract(const char *base, char *root, size_t length) {
    FILE *f=fopen("retail.nbp","rb");
    if (!f) return -9;
    struct stat st;
    int rc=fstat(fileno(f),&st) ? -9 : install(f,st.st_size,base,root,length);
    fclose(f);
    return rc;
}
#endif
