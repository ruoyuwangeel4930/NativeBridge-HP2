/* Only synthetic arguments and a hand-made resource directory are used.
 * This binary links the HLE runtime with an empty guest dispatch table. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"

extern void nb_extra_register(void);
const recomp_dispatch_entry_t recomp_dispatch_table[] = {{0, NULL}};
const uint32_t recomp_dispatch_count = 0;

/* The POSIX socket shim references user32's message pump. Synthetic checks
 * never open a connection or enqueue a window message. */
void hle_post_message(uint32_t hwnd, uint32_t msg, uint32_t w, uint32_t l) {
    (void)hwnd; (void)msg; (void)w; (void)l;
    assert(!"unexpected event");
}

static unsigned checks;
#define CHECK(x) do { assert(x); ++checks; } while (0)
#define WIDE(literal) hle_scratch_copy(u##literal, (uint32_t)sizeof(u##literal))
#define CALL(name, ...) invoke(name, (int)(sizeof((uint32_t[]){0,__VA_ARGS__})/4-1), \
                               ((uint32_t[]){0,__VA_ARGS__}) + 1)
static uint32_t invoke(const char *name, int count, const uint32_t *args) {
    uint32_t target = hle_resolve(name);
    assert(target);
    return hle_call_guest(target,count,args);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    nb_extra_register();
    int total = hle_shim_total();
    CHECK(total == 41);
    nb_extra_register();
    CHECK(total == hle_shim_total());
    hle_mem_init();
    hle_set_drive('C', argv[1]);
    win32hle_register(win32hle_kernel32);
    win32hle_register(win32hle_kernel32_ext);
    win32hle_register(win32hle_kernel32_crt);
    win32hle_register(win32hle_module);
    win32hle_register(win32hle_wsock32);
    mach_enter();

    uint32_t out = hle_scratch(4096), input = hle_guest_strdup("C:\\fixture.dat");
    CHECK(CALL("GetLongPathNameA",input,0,0) == strlen(hle_ptr(input)) + 1);
    CHECK(CALL("GetLongPathNameA",input,out,512) == strlen(hle_ptr(input)));
    CHECK(strcmp(hle_ptr(input),hle_ptr(out)) == 0);
    CHECK(CALL("GetLongPathNameA",input,input,512) == strlen(hle_ptr(input)));
    CHECK(CALL("GetLongPathNameA",hle_guest_strdup("C:\\absent.dat"),out,512) == 0);
    CHECK(hle_get_last_error() == 2);
    uint32_t file = CALL("CreateFileW",WIDE("C:\\fixture.dat"),0x80000000,1,0,3,0,0);
    CHECK(file != UINT32_MAX && file != 0);
    CHECK(CALL("GetFileSize",file,0) == 5);
    CHECK(CALL("CloseHandle",file) == 1);
    file = CALL("CreateFileW",WIDE("C:\\\u8d5b\U0001f697.dat"),0x80000000,1,0,3,0,0);
    CHECK(file != UINT32_MAX && file != 0);
    CHECK(CALL("GetFileSize",file,0) == 4);
    CHECK(CALL("CloseHandle",file) == 1);
    uint32_t broken = hle_scratch(4);
    MEM16(broken)=0xd812;
    CHECK(CALL("CreateFileW",broken,0x80000000,1,0,3,0,0) == UINT32_MAX);
    CHECK(hle_get_last_error() == 1113);
    CHECK(CALL("CreateFileW",WIDE("C:\\missing.dat"),0x80000000,1,0,3,0,0) == UINT32_MAX);
    CHECK(CALL("CreateFileW",0,0x80000000,1,0,3,0,0) == UINT32_MAX);

    uint32_t image = hle_scratch(4096), root = image + 256;
    CHECK(hle_module_add("C:\\sample.exe", image, 256, 256, 1) >= 0);
    MEM16(root+14) = 1; MEM32(root+16) = 10; MEM32(root+20) = 0x80000020;
    MEM16(root+32+14) = 1; MEM32(root+32+16) = 42; MEM32(root+32+20) = 0x80000040;
    MEM16(root+64+14) = 1; MEM32(root+64+16) = 1033; MEM32(root+64+20) = 96;
    CHECK(CALL("FindResourceW",0,42,10) == root + 96);
    CHECK(CALL("FindResourceW",image,WIDE("#42"),WIDE("#10")) == root + 96);
    CHECK(CALL("FindResourceW",image,24,10) == 0);
    MEM16(root+32+14)=0; MEM16(root+32+12)=1; MEM32(root+32+16)=0x80000080;
    MEM16(root+128)=4; memcpy(hle_ptr(root+130),u"NAME",8);
    CHECK(CALL("FindResourceW",image,WIDE("name"),10) == root + 96);
    for (unsigned b=0; b<256; ++b) CHECK(!CALL("IsDBCSLeadByte",b));

    uint32_t set = hle_scratch(260);
    MEM32(set) = 2; MEM32(set+4) = 3; MEM32(set+8) = 42;
    CHECK(CALL("__WSAFDIsSet",42,set) == 1);
    CHECK(CALL("__WSAFDIsSet",7,set) == 0);
    CHECK(CALL("__WSAFDIsSet",0,0) == 0);
    CHECK(CALL("ws2_32.dll#151",42,set) == 1);
    CHECK(CALL("ws2_32.dll#9",0x1234) == 0x3412);
#ifdef NB_TEST_OFFLINE
    CHECK(CALL("ws2_32.dll#115",0x101,0) == 10091);
    CHECK(CALL("ws2_32.dll#11",hle_guest_strdup("127.0.0.1")) == UINT32_MAX);
    CHECK(CALL("ws2_32.dll#12",0x0100007fu) == 0);
#else
    CHECK(CALL("ws2_32.dll#11",hle_guest_strdup("127.0.0.1")) == 0x0100007fu);
    uint32_t loopback = CALL("ws2_32.dll#12",0x0100007fu);
    CHECK(loopback && strcmp(hle_ptr(loopback),"127.0.0.1") == 0);
#endif
    CHECK(CALL("ws2_32.dll#1",0,0,0) == UINT32_MAX);
    CHECK(CALL("ws2_32.dll#111") == 10050);
    CHECK(CALL("accept",0,0,0) == UINT32_MAX);
    CHECK(CALL("WSAGetLastError") == 10050);
    CHECK(CALL("shutdown",0,1) == UINT32_MAX);
    CHECK(CALL("WSAGetLastError") == 10050);
    CHECK(CALL("gethostbyaddr",0,0,0) == 0);
    CHECK(CALL("WSAGetLastError") == 10050);
    CHECK(CALL("TerminateThread",0,0) == 0 && hle_get_last_error() == 6);
    CHECK(CALL("ImmDestroyContext",0) == 0 && hle_get_last_error() == 6);

    uint32_t fmt = WIDE("[%s] %04d %X %% %S %d"), ws = WIDE("\u8d5b");
    uint32_t as = hle_guest_strdup("test");
    uint32_t len = CALL("wsprintfW",out,fmt,ws,(uint32_t)-1,0x3f,as,INT32_MIN);
    CHECK(len == sizeof(u"[\u8d5b] -001 3F % test -2147483648")/2 - 1);
    CHECK(memcmp(hle_ptr(out),u"[\u8d5b] -001 3F % test -2147483648",2*(len+1)) == 0);
    CHECK(CALL("wsprintfW",out,WIDE("%n"),as) == 0);
    CHECK(hle_get_last_error() == 87 && MEM16(out) == 0);
    CHECK(CALL("wsprintfW",out,WIDE("%2000s"),ws) == 0 && hle_get_last_error()==122);
    CHECK(CALL("FormatMessageW",0x1000,0,5,0,out,2,0) == 0 && hle_get_last_error()==122);
    CHECK(CALL("FormatMessageW",0x1000,0,5,0,out,1024,0) == 19);
    CHECK(memcmp(hle_ptr(out),u"Access is denied.\r\n",40) == 0);
    uint32_t p = hle_scratch(4);
    CHECK(CALL("FormatMessageW",0x1100,0,5,0,p,0,0) == 19);
    CHECK(memcmp(hle_ptr(MEM32(p)),u"Access is denied.\r\n",40) == 0);
    CHECK(CALL("LocalFree",MEM32(p)) == 0);
    CHECK(CALL("FormatMessageW",0x400,WIDE("ok%n%0test"),0,0,out,64,0) == 4);
    CHECK(memcmp(hle_ptr(out),u"ok\r\n",10) == 0);
    CHECK(CALL("FormatMessageW",0x1000,0,123456,0,out,64,0) == 0);
    CHECK(hle_get_last_error()==317);
    mach_leave();
    printf("Extra imports: %u checks passed. No game executable loaded.\n",checks);
}
