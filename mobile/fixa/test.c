// Build as a standalone host executable. No guest binary or game assets needed.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { DRIVER = 0x1450d354, ACTOR = 0x15200000 };
static uint32_t drivers[16 * 0xfe0 / 4], actors[16 * 0x1d0 / 4];
static unsigned actor_reads;

static void *address(uint32_t va) {
    if (va - DRIVER < sizeof drivers)
        return (unsigned char *)drivers + (va - DRIVER);
    if (va - ACTOR < sizeof actors) {
        ++actor_reads;
        return (unsigned char *)actors + (va - ACTOR);
    }
    fprintf(stderr, "invalid guest memory reference at %08x\n", va);
    abort();
}
#define MEM8(x) (*(uint8_t *)address(x))
#define MEM32(x) (*(uint32_t *)address(x))
#include "binding.inc"

static void activate(uint32_t driver, uint32_t actor) {
    MEM32(actor) = 0x6584f4;
    MEM32(actor + 0x180) = 0xabc;
    MEM32(driver + 0x34) = actor;
    nb_driver_bind(driver, actor);
    MEM8(driver + 0xc) = 1;
}

static uint32_t animate(uint32_t driver) {
    unsigned reads = actor_reads;
    nb_driver_reconcile(driver, 0x42de06);
    assert(actor_reads == reads);
    if (!MEM8(driver + 0xc)) return 0;
    uint32_t actor = MEM32(driver + 0x34);
    return actor ? MEM32(actor + 0x180) : 0;
}

int main(void) {
    for (unsigned i = 0; i < 16; ++i)
        activate(DRIVER + i * 0xfe0, ACTOR + i * 0x1d0);
    assert(animate(DRIVER) == 0xabc);
    MEM32(DRIVER + 0x34) = 0xaf; // 0.4 tombstone. The old read would hit 0x22f.
    assert(animate(DRIVER) == 0xabc && MEM32(DRIVER + 0x34) == ACTOR);
    nb_driver_forget(0, ACTOR);
    MEM32(DRIVER + 0x34) = 0xaf;
    assert(!animate(DRIVER) && !MEM8(DRIVER + 0xc) && !MEM32(DRIVER + 0x34));
    activate(DRIVER, ACTOR);
    nb_driver_forget(DRIVER, 0);
    MEM32(DRIVER + 0x34) = 0xaf;
    assert(!animate(DRIVER) && !MEM8(DRIVER + 0xc));
    activate(DRIVER, ACTOR);
    activate(DRIVER + 0xfe0, ACTOR); // address reused by another owner
    MEM32(DRIVER + 0x34) = 0xaf;
    assert(!animate(DRIVER));
    MEM32(DRIVER + 0xfe0 + 0x34) = 0xaf;
    assert(animate(DRIVER + 0xfe0) == 0xabc);
    activate(DRIVER, ACTOR + 0x1d0);
    MEM32(ACTOR + 0x1d0) = 0;
    nb_driver_bind(DRIVER, ACTOR + 0x1d0);
    MEM32(DRIVER + 0x34) = 0xaf;
    assert(!animate(DRIVER));
    MEM32(DRIVER + 0x34) = 0x12345678;
    MEM8(DRIVER + 0xc) = 1;
    nb_driver_reconcile(DRIVER, 0x42dd16);
    assert(MEM32(DRIVER + 0x34) == 0x12345678 && MEM8(DRIVER + 0xc));
    puts("VehicleDriver lifecycle and 0x22f regression passed");
}
