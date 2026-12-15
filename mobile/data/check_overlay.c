/* Run in a fresh temporary directory. All fixtures are local placeholders. */
#include "audio_overlay.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    char save[PATH_MAX];
    const char *marker="save/audio/music/Track0.asf";
    const char *sibling="save/audio/music/Track1.asf";
    struct stat st;
    assert(!mkdir("save",0700) && realpath("save",save));
    assert(nb_cleanup_marker(NULL)==-1 && nb_cleanup_marker("/")==-1);
    assert(!nb_cleanup_marker(save));
    assert(!mkdir("save/audio",0700) && !mkdir("save/audio/music",0700));
    assert(!nb_cleanup_marker(save));
    assert(!close(open(marker,O_CREAT|O_EXCL|O_WRONLY,0600)));
    assert(!close(open(sibling,O_CREAT|O_EXCL|O_WRONLY,0600)));
    assert(!nb_cleanup_marker(save) && !nb_cleanup_marker(save));
    assert(lstat(marker,&st)==-1 && errno==ENOENT && !lstat(sibling,&st));
    int fd=open(marker,O_CREAT|O_EXCL|O_WRONLY,0600);
    assert(fd>=0 && write(fd,"x",1)==1 && !close(fd));
    assert(!nb_cleanup_marker(save) && !lstat(marker,&st) && st.st_size==1);
    assert(!unlink(marker) && !link(sibling,marker));
    assert(nb_cleanup_marker(save)==-1 && !lstat(marker,&st) && st.st_nlink==2);
    assert(!unlink(marker) && !symlink("Track1.asf",marker));
    assert(nb_cleanup_marker(save)==-1 && !lstat(marker,&st) && S_ISLNK(st.st_mode));
    assert(!unlink(marker) && !mkdir(marker,0700));
    assert(nb_cleanup_marker(save)==-1 && !lstat(marker,&st) && S_ISDIR(st.st_mode));
    assert(!rmdir(marker) && !close(open(marker,O_CREAT|O_EXCL|O_WRONLY,0600)));
    const char *const dirs[]={"save/audio/music","save/audio","save"};
    char target[PATH_MAX];
    assert(realpath(".",target) && strlen(target)+8<sizeof target);
    strcat(target,"/other");
    for (unsigned i=0; i<sizeof dirs/sizeof dirs[0]; ++i) {
        assert(!rename(dirs[i],target) && !symlink(target,dirs[i]));
        assert(nb_cleanup_marker(save)==-1 && !lstat(marker,&st) && st.st_size==0);
        assert(!unlink(dirs[i]) && !rename(target,dirs[i]));
    }
    puts("Legacy music overlay cleanup passed");
    return 0;
}
