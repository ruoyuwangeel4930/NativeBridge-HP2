/*
 * Additional PE32 import handlers for the offline Android host.
 * Register once before IAT binding. No guest code or assets are included.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"

enum {
    FILE_NOT_FOUND = 2, ACCESS_DENIED = 5, INVALID_HANDLE_ERROR = 6,
    NO_MEMORY = 8, INVALID_PARAMETER = 87, NOT_IMPLEMENTED = 120,
    SMALL_BUFFER = 122, PATH_TOO_LONG = 206, UNKNOWN_MESSAGE = 317,
    INVALID_ENCODING = 1113, NET_DOWN = 10050
};

static uint32_t call(const char *name, int count, const uint32_t *args, uint32_t failure) {
    uint32_t va = hle_resolve(name);
    if (va) return hle_call_guest(va, count, args);
    hle_set_last_error(NOT_IMPLEMENTED);
    return failure;
}

/* The filesystem accepts native UTF-8. The PE resource lookup accepts ASCII
 * names or 16-bit atoms, and also recognises numeric names such as "#14". */
static bool narrow(uint32_t va, bool resource, uint32_t *result) {
    if (resource && va < 65536) { *result = va; return true; }
    if (va < 65536 || va > UINT32_MAX - 4096 || (va & 1)) {
        hle_set_last_error(INVALID_PARAMETER); return false;
    }
    char buf[1024];
    size_t len = 0;
    const uint16_t *s = hle_ptr(va);
    for (;;) {
        unsigned c = *s++;
        if (!c) break;
        if (resource && c > 127) goto invalid;
        if (c >= 0xd800 && c <= 0xdbff) {
            unsigned lo = *s++;
            if (lo < 0xdc00 || lo > 0xdfff) goto invalid;
            c = 0x10000 + ((c - 0xd800) << 10) + lo - 0xdc00;
        } else if (c >= 0xdc00 && c <= 0xdfff) goto invalid;
        unsigned size = c < 128 ? 1 : c < 2048 ? 2 : c < 65536 ? 3 : 4;
        if (len + size >= sizeof(buf)) { hle_set_last_error(PATH_TOO_LONG); return false; }
        const unsigned prefix[] = { 0, 0, 0xc0, 0xe0, 0xf0 };
        for (unsigned i = size; i > 1; --i, c >>= 6) buf[len+i-1] = (char)(128 | (c & 63));
        buf[len] = (char)(prefix[size] | c);
        len += size;
    }
    buf[len] = 0;
    *result = hle_scratch_copy(buf, (uint32_t)len + 1);
    return true;
invalid:
    hle_set_last_error(INVALID_ENCODING);
    return false;
}

static void nb_CreateFileW(void) {
    uint32_t mark = hle_scratch_mark(), result = UINT32_MAX;
    uint32_t args[7] = {0, A32(1), A32(2), A32(3), A32(4), A32(5), A32(6)};
    if (narrow(A32(0), false, args)) result = call("CreateFileA", 7, args, UINT32_MAX);
    hle_scratch_release(mark);
    RET(result, 7);
}

static void nb_FindResourceW(void) {
    uint32_t mark = hle_scratch_mark(), result = 0;
    uint32_t args[3] = { A32(0), 0, 0 };
    if (narrow(A32(1), true, args+1) && narrow(A32(2), true, args+2))
        result = call("FindResourceA", 3, args, 0);
    hle_scratch_release(mark);
    RET(result, 3);
}

/* No 8.3 aliases in the mounted directory. Only an existing path in that
 * namespace is already long. Do not expose the host's absolute path. */
static void nb_GetLongPathNameA(void) {
    const char *name = ASTR(0);
    char host[1024];
    size_t len = name ? strnlen(name, sizeof(host)) : 0;
    if (!len) { hle_set_last_error(INVALID_PARAMETER); RET(0,3); }
    if (len == sizeof(host)) { hle_set_last_error(PATH_TOO_LONG); RET(0,3); }
    if (!hle_host_path(name, host, sizeof(host))) {
        hle_set_last_error(FILE_NOT_FOUND); RET(0,3);
    }
    if (A32(2) <= len) RET(len + 1,3);
    if (!A32(1)) { hle_set_last_error(INVALID_PARAMETER); RET(0,3); }
    memmove(APTR(1), name, len + 1);
    RET(len,3);
}

static void nb_IsDBCSLeadByte(void) {
    /* Ask the host CRT for the active code page's lead-byte ranges. */
    uint32_t mark = hle_scratch_mark(), va = hle_scratch(20), byte = A32(0) & 255u;
    uint32_t args[2] = {0,va};
    bool match = false;
    if (call("GetCPInfo", 2, args, 0)) {
        const uint8_t *info = hle_ptr(va);
        for (unsigned i = 6; i < 18 && info[i]; i += 2)
            if (byte >= info[i] && byte <= info[i+1]) { match = true; break; }
    }
    hle_scratch_release(mark);
    RET(match,1);
}

static void nb_FDIsSet(void) {
    /* Win32 fd_set is a count and 64 SOCKET values, matching w_select. */
    uint32_t s = A32(0), set = A32(1);
    if (!set || set > UINT32_MAX - 260) RET(0,2);
    unsigned n = MEM32(set);
    for (unsigned i = 0; i < n && i < 64; ++i)
        if (MEM32(set + 4 + i * 4) == s) RET(1,2);
    RET(0,2);
}

/* The Android application requests no network permission. Report the failure
 * to Winsock rather than starting host networking or inventing connections. */
static void offline(void) {
    uint32_t error = NET_DOWN;
    (void)call("WSASetLastError",1,&error,0);
}
static void nb_accept(void) { offline(); RET(UINT32_MAX,3); }
static void nb_shutdown(void) { offline(); RET(UINT32_MAX,2); }
static void nb_gethostbyaddr(void) { offline(); RET(0,3); }

/* This host has no IME handles. Its ImmCreateContext already returns NULL. */
static void nb_ImmDestroyContext(void) {
    hle_set_last_error(INVALID_HANDLE_ERROR);
    RET(0,1);
}

/* Never asynchronously kill a host thread. The Win32 pseudo-handle for the
 * calling thread can use the runtime's own ExitThread path. */
static void nb_TerminateThread(void) {
    uint32_t handle = A32(0);
    if (handle == 0xfffffffeu) {
        uint32_t code = A32(1);
        (void)call("ExitThread",1,&code,0);
        RET(0,2);
    }
    hle_set_last_error(hle_handle_obj(handle,HLE_H_THREAD) ? ACCESS_DENIED : INVALID_HANDLE_ERROR);
    RET(0,2);
}

#include "format.inc"

static const win32hle_shim additions[] = {
    { "CreateFileW", nb_CreateFileW }, { "FindResourceW", nb_FindResourceW },
    { "FormatMessageW", nb_FormatMessageW }, { "wsprintfW", nb_wsprintfW },
    { "IsDBCSLeadByte", nb_IsDBCSLeadByte }, { "GetLongPathNameA", nb_GetLongPathNameA },
    { "__WSAFDIsSet", nb_FDIsSet }, { "ImmDestroyContext", nb_ImmDestroyContext },
    { "accept", nb_accept }, { "shutdown", nb_shutdown }, { "gethostbyaddr", nb_gethostbyaddr },
    { "TerminateThread", nb_TerminateThread },
    { NULL, NULL }
};

/* WS2_32 is imported by ordinal. Its ordinals 10, 11 and 12 differ
 * from WSOCK32's. Match the implementation by symbol, never by number.
 * The underlying tables are static and available even before hp2_run. */
#define WSA(number, name) { "ws2_32.dll#" #number, #name }
static const struct { const char *key, *name; } aliases[] = {
    WSA(1,accept), WSA(2,bind), WSA(3,closesocket), WSA(4,connect),
    WSA(6,getsockname), WSA(7,getsockopt), WSA(8,htonl), WSA(9,htons),
    WSA(10,ioctlsocket), WSA(11,inet_addr), WSA(12,inet_ntoa), WSA(13,listen),
    WSA(14,ntohl), WSA(15,ntohs), WSA(16,recv), WSA(17,recvfrom),
    WSA(18,select), WSA(19,send), WSA(20,sendto), WSA(21,setsockopt),
    WSA(22,shutdown), WSA(23,socket), WSA(51,gethostbyaddr), WSA(52,gethostbyname),
    WSA(57,gethostname), WSA(111,WSAGetLastError), WSA(115,WSAStartup),
    WSA(116,WSACleanup), WSA(151,__WSAFDIsSet), {NULL,NULL}
};
#undef WSA

static recomp_func_t by_name(const win32hle_shim *shims, const char *name) {
    for (; shims->name; ++shims)
        if (!strcmp(shims->name,name)) return shims->fn;
    return NULL;
}

void nb_extra_register(void) {
    for (unsigned i = 0; aliases[i].key; ++i) {
        if (hle_resolve(aliases[i].key)) continue;
        recomp_func_t fn = by_name(win32hle_wsock32, aliases[i].name);
        if (!fn) fn = by_name(additions, aliases[i].name);
        if (fn) {
            const win32hle_shim single[] = { {aliases[i].key,fn}, {NULL,NULL} };
            win32hle_register(single);
        }
    }
    for (const win32hle_shim *s = additions; s->name; ++s) {
        if (!hle_resolve(s->name)) {
            const win32hle_shim single[] = { *s, {NULL,NULL} };
            win32hle_register(single);
        }
    }
}
