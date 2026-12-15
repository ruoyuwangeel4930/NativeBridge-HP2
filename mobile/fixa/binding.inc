/*
 * The game has one guest execution thread and an array of 16 vehicle models
 * (0x430b97/0x430ce2/0x430ea3). Track only initialized driver actors. Never
 * follow a candidate read from the damaged field to try to identify it.
 */
#ifdef __ANDROID__
#include <android/log.h>
#define NB_DRIVER_REPORT(...) __android_log_print(ANDROID_LOG_WARN, "NativeBridge", __VA_ARGS__)
#else
#include <stdio.h>
#define NB_DRIVER_REPORT(...) fprintf(stderr, __VA_ARGS__)
#endif

enum { NB_DRIVER_COUNT = 16 };
static struct {
    uint32_t driver, actor;
} nb_driver_slots[NB_DRIVER_COUNT];

void nb_driver_forget(uint32_t driver, uint32_t actor) {
    for (unsigned i = 0; i < NB_DRIVER_COUNT; ++i) {
        if ((driver && nb_driver_slots[i].driver == driver) ||
            (actor && nb_driver_slots[i].actor == actor)) {
            nb_driver_slots[i].driver = nb_driver_slots[i].actor = 0;
        }
    }
}

static void nb_driver_bind(uint32_t driver, uint32_t actor) {
    nb_driver_forget(driver, actor);
    // ESI is the live object just initialized by InitActor. The final actor
    // vtable is written by 0x401d34. Never trust the field alone as proof.
    if (actor < 0x10000u || MEM32(actor) != 0x6584f4u ||
        MEM32(driver + 0x34u) != actor) return;
    for (unsigned i = 0; i < NB_DRIVER_COUNT; ++i) {
        if (!nb_driver_slots[i].driver) {
            nb_driver_slots[i].driver = driver;
            nb_driver_slots[i].actor = actor;
            return;
        }
    }
    NB_DRIVER_REPORT("VehicleDriver binding table full at %08x\n", driver);
}

void nb_driver_reconcile(uint32_t driver, uint32_t site) {
    if (!MEM8(driver + 0xcu)) return;
    const uint32_t observed = MEM32(driver + 0x34u);
    if (observed >= 0x10000u) return; // Leave all normal guest pointers unchanged.
    uint32_t actor = 0;
    for (unsigned i = 0; i < NB_DRIVER_COUNT; ++i) {
        if (nb_driver_slots[i].driver == driver) {
            actor = nb_driver_slots[i].actor;
            break;
        }
    }
    // No live binding means the same inactive state as the constructor and
    // release path. Do not allocate a new actor in the middle of rendering.
    if (!actor) MEM8(driver + 0xcu) = 0;
    MEM32(driver + 0x34u) = actor;
    NB_DRIVER_REPORT("VehicleDriver site=%08x driver=%08x observed=%08x restored=%08x\n",
                     site, driver, observed, actor);
}
#undef NB_DRIVER_REPORT
