/* Synthetic calls through the actual host. No external image, audio device, or
 * Vulkan driver is needed. Only this test contains the synthetic dispatch. */
#ifdef NDEBUG
#error "The synthetic host fixture requires assertions"
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "pe_format.h"
#include "win32hle.h"
#include "hp2.h"

static void on_pad(void) {
    assert((MEM32(A32(0) + 36) & 0xff) == 4);
    memcpy(APTR(1), hle_ptr(A32(0) + 4), 16);
    RET(1, 2);
}

enum { TEST_ENTRY = 0x401000, TEST_CALLBACK = 0x409000 };
static void synthetic_entry(void);
const recomp_dispatch_entry_t recomp_dispatch_table[] = {{TEST_ENTRY, synthetic_entry}, {TEST_CALLBACK, on_pad}};
const uint32_t recomp_dispatch_count = 2;
void hp2_call_chain(void) { abort(); }

static void memory(void) {
    hle_mem_init();
    assert((uintptr_t)g_mem_base == RECOMP_MEM_BASE);
    assert(hle_ptr(0) == NULL && hle_va(NULL) == 0);
    const uint32_t start = 0x400000, n = 0x20000;
    assert(hle_vm_reserve(1, 0x1000) == 0);
    assert(hle_vm_reserve(0xffff0000, 0x10001) == 0);
    assert(hle_vm_reserve(start, n) == start);
    assert(hle_vm_reserve(start + 0x18000, n) == 0);
    assert(hle_va(hle_ptr(start)) == start);
    memset(hle_ptr(start), 0x57, n);
    hle_vm_zero(start + 4096, n - 8192);
    for (uint32_t i = 0; i < n; ++i)
        assert(MEM8(start+i) == (i < 4096 || i >= n-4096 ? 0x57 : 0));
    hle_vm_release(start, n);
    assert(hle_vm_reserve(start, n) == start);
    assert(MEM32(start) == 0 && MEM32(start+n-4) == 0);
    hle_vm_release(start, n);
    printf("mapping, overlap rejection, partial-page decommit passed (%d B host pages)\n", getpagesize());
}

static uint32_t method(uint32_t obj, uint32_t index) {
    assert(obj && MEM32(obj));
    uint32_t addr = MEM32(MEM32(obj) + index * 4);
    assert(addr && hle_name(addr));
    return addr;
}

static void gamepad(void) {
    uint32_t out = hle_va(hle_alloc(4)), guid = hle_va(hle_alloc(16)), state = hle_va(hle_alloc(80));
    assert(out && guid && state);
    uint32_t factory = hle_resolve("DirectInputCreateA");
    assert(factory && !hle_call_guest(factory, 4, (uint32_t[]){ 0, 0x700, out, 0 }));
    uint32_t input = MEM32(out);
    assert(!hle_call_guest(method(input,4), 5, (uint32_t[]){input, 4, TEST_CALLBACK, guid, 1}));
    assert(MEM32(guid));
    MEM32(out) = 0;
    assert(!hle_call_guest(method(input,3), 4, (uint32_t[]){input, guid, out, 0}));
    uint32_t pad = MEM32(out);
    assert(!hle_call_guest(method(pad,7), 1, &pad));
    uint32_t read = method(pad,9);
    assert(hle_call_guest(read, 3, (uint32_t[]){pad, 79, state}) == 0x80070057u);
    for (uint32_t mask = 0; mask < 1u << HP2_PAD_BUTTONS; mask++) {
        hp2_pad p = {{(uint16_t)(mask*61), 32767, 65000, 1, 65001, 2}, mask, (int32_t)(mask%8)*45};
        hp2_pad_set(&p);
        assert(!hle_call_guest(read, 3, (uint32_t[]){pad, 80, state}));
        for (int i = 0; i < 6; i++) assert(MEM32(state + i*4) == p.axis[i]);
        assert(MEM32(state + 32) == (uint32_t)(p.hat * 100));
        for (int i = 0; i < 32; i++) assert(MEM8(state + 48 + i) == ((mask & (1u<<i)) ? 128 : 0));
    }
    hp2_pad_set(NULL);
    assert(!hle_call_guest(read, 3, (uint32_t[]){pad, 80, state}));
    assert(MEM32(state)==32767 && MEM32(state+32)==UINT32_MAX && MEM32(state+48)==0 && MEM32(state+52)==0);
    assert(!hle_call_guest(method(pad,2), 1, &pad));
    assert(!hle_call_guest(method(input,2), 1, &input));
    hle_free(hle_ptr(out));
    hle_free(hle_ptr(guid));
    hle_free(hle_ptr(state));
    printf("DirectInput enumeration, creation, %u button masks, axes, D-pad and reset passed\n", 1u << HP2_PAD_BUTTONS);
}

static void display(void) {
    assert(hle_resolve("Direct3DCreate8"));
    uint32_t count = hle_resolve("IDirect3D8::GetAdapterModeCount");
    uint32_t enumerate = hle_resolve("IDirect3D8::EnumAdapterModes");
    uint32_t out = hle_va(hle_alloc(16));
    assert(count && enumerate && out);
    uint32_t n = hle_call_guest(count, 2, (uint32_t[]){0, 0});
    assert(n > 0 && (n%2)==0);
    for (uint32_t i = 0; i < n; i++) {
        assert(!hle_call_guest(enumerate, 4, (uint32_t[]){0, 0, i, out}));
        assert(MEM32(out) == hp2_modes[i%(n/2)].width);
        assert(MEM32(out+4) == hp2_modes[i%(n/2)].height);
        assert(MEM32(out+8) == 60 && MEM32(out+12) != 0);
    }
    assert(hle_call_guest(enumerate, 4, (uint32_t[]){0, 0, n, out}) != 0);
    hle_free(hle_ptr(out));
    printf("%u D3D8 display modes, invalid mode rejection passed (no renderer)\n", n);
}

/* A PE32 data fixture with one section, three named imports and no machine
 * instructions. hp2_run must map it and dispatch via our test table above. */
static void image(const char *file) {
    uint8_t b[1024] = {0};
    pe_dos_header *dos = (pe_dos_header *)b;
    dos->e_magic = 0x5a4d;
    dos->e_lfanew = 64;
    pe_nt_headers32 *nt = (pe_nt_headers32 *)&b[64];
    nt->Signature = 0x4550;
    nt->FileHeader.Machine = 0x14c;
    nt->FileHeader.NumberOfSections = 1;
    nt->FileHeader.SizeOfOptionalHeader = sizeof(pe_opt_header32);
    nt->OptionalHeader = (pe_opt_header32){
        .Magic=0x10b, .ImageBase=0x400000, .AddressOfEntryPoint=0x1000,
        .SizeOfHeaders=512, .SizeOfImage=8192, .SectionAlignment=4096,
        .FileAlignment=512, .NumberOfRvaAndSizes=16,
        .DataDirectory[PE_DIR_IMPORT]={0x1000, 2*sizeof(pe_import_descriptor)}
    };
    pe_section_header *sec = (pe_section_header *)(nt + 1);
    sec->VirtualSize = sec->SizeOfRawData = sec->PointerToRawData = 512;
    sec->VirtualAddress = 4096;
    pe_import_descriptor *imp = (pe_import_descriptor *)&b[512];
    imp->Name = 0x1040;
    imp->OriginalFirstThunk = 0x1060;
    imp->FirstThunk = 0x1080;
    memcpy(&b[512+0x40], "KERNEL32.dll", 13);
    const uint32_t ilt[] = {0x10a0,0x10c0,0x10e0,0};
    memcpy(&b[512+0x60], ilt, sizeof ilt);
    strcpy((char *)&b[512+0xa2], "GetCurrentProcessId");
    strcpy((char *)&b[512+0xc2], "GetCommandLineA");
    strcpy((char *)&b[512+0xe2], "GetModuleHandleA");
    FILE *f = fopen(file,"wb");
    assert(f && fwrite(b,1,sizeof b,f)==sizeof b && fclose(f)==0);
}

static void synthetic_entry(void) {
    const uint32_t iat = TEST_ENTRY + 0x80;
    assert(hle_call_guest(MEM32(iat),0,NULL) == (uint32_t)getpid());
    uint32_t line = hle_call_guest(MEM32(iat+4),0,NULL);
    assert(line && strstr(hle_ptr(line), "fixture.bin") && strstr(hle_ptr(line), "check"));
    assert(hle_call_guest(MEM32(iat+8),1,(uint32_t[]){0})==0x400000);
    assert(hle_resolve("dsound.dll#1") && hle_resolve("dsound.dll#6") && hle_resolve("timeSetEvent"));
    gamepad();
    display();
    RET(37,0);
}

int main(void) {
    memory();
    char temp[] = "host.XXXXXX";
    char cwd[4096];
    assert(getcwd(cwd,sizeof cwd) && mkdtemp(temp) && !chdir(temp));
    image("fixture.bin");
    assert(!mkdir("Controllers",0700) && !mkdir("save",0700));
    FILE *f = fopen("Controllers/defaults.ini","wb");
    assert(f && fputs("[joystick 0]\nname = A\n",f)>=0 && !fclose(f));
    f = fopen("Controllers/definitions.ini","wb");
    assert(f && !fclose(f));
    assert(hp2_run(".", "fixture.bin", "save", "check")==37);
    char text[4096] = {0};
    f = fopen("save/Controllers/defaults.ini","rb");
    assert(f && fread(text,1,sizeof text-1,f)>0 && !fclose(f));
    assert(strstr(text,"[joystick 1]") && strstr(text,"InputGas = axis 9")
           && strstr(text,"InputBrake = axis 8") && strstr(text,"InputShiftUp = button 5")
           && strstr(text,"InputShiftDown = button 4") && strstr(text,"InputHandBrake = button 2")
           && strstr(text,"InputCycleCamera = button 3") && strstr(text,"InputLookBehind = button 0")
           && strstr(text,"InputHorn = button 1"));
    puts("Synthetic PE startup, IAT, guest dispatch and trigger and button defaults passed");
    unlink("fixture.bin");
    unlink("Controllers/definitions.ini");
    unlink("Controllers/defaults.ini");
    unlink("save/Controllers/definitions.ini");
    unlink("save/Controllers/defaults.ini");
    rmdir("save/Controllers");
    rmdir("Controllers");
    rmdir("save");
    assert(!chdir(cwd) && !rmdir(temp));
    return 0;
}
