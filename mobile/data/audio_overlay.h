#pragma once
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Run on the canonical private save path before activating the overlay.
 * v04 created exactly this empty file, which would hide the real first track.
 * Open each directory independently so links cannot redirect the removal. */
static int nb_cleanup_marker(const char *save) {
    if (!save || save[0]!='/' || save[strlen(save)-1]=='/') {
        errno=EINVAL;
        return -1;
    }
    const char *const dirs[]={save,"audio","music"};
    const char *marker="Track0.asf";
    struct stat st;
    int fd=AT_FDCWD, error=0;
    for (unsigned i=0; i<sizeof dirs/sizeof dirs[0]; ++i) {
        int next=openat(fd,dirs[i],O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if (next<0) {
            error=errno;
            break;
        }
        if (fd!=AT_FDCWD) close(fd);
        fd=next;
        if (fstat(fd,&st)) { error=errno; break; }
        if (!S_ISDIR(st.st_mode) || st.st_uid!=geteuid()) { error=EPERM; break; }
    }
    if (!error) {
        if (fstatat(fd,marker,&st,AT_SYMLINK_NOFOLLOW)) error=errno;
        else if (!S_ISREG(st.st_mode) || st.st_uid!=geteuid() || st.st_nlink!=1) error=EPERM;
        else if (!st.st_size && unlinkat(fd,marker,0)) error=errno;
    }
    if (fd!=AT_FDCWD) close(fd);
    if (!error || error==ENOENT) return 0;
    errno=error;
    return -1;
}
