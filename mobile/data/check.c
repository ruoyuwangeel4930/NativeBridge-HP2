#include "extract.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc<2 || argc>3) return 2;
    char root[2048]={0};
    size_t n = argc==3 ? strtoul(argv[2],NULL,10) : sizeof root;
    if (n>sizeof root) return 2;
    int rc=nb_extract(argv[1],root,n);
    if (rc) { fprintf(stderr,"nb_extract=%d\n",rc); return 1; }
    puts(root);
    return 0;
}
