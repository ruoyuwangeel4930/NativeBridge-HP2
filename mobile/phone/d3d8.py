#!/usr/bin/env python3
"""Build the phone's Present notification without changing the shared source."""
import sys
from pathlib import Path

source = Path("hp2/d3d8.c").read_text()
def replace_once(old, new):
    global source
    if source.count(old) != 1:
        raise SystemExit("Review updated hp2/d3d8.c before building the Android graphics adapter")
    source = source.replace(old, new)

replace_once('#include "hp2.h"', '''#include "hp2.h"
#include <android/log.h>
#define HP2_VB_METER 1
uint64_t nb_vb_begin(void);
void nb_vb_end(uint64_t stamp, unsigned discarded, unsigned fallback, unsigned bytes);
void nb_first_draw(void);
void nb_present_begin(void);
void nb_present_end(void);
void nb_pace(void);
void nb_meter_frame(unsigned id, unsigned draws);
static unsigned nb_draws;
#define HP2_COUNT_DRAW() do { if (!nb_draws++) nb_first_draw(); } while (0)''')
replace_once('    HRESULT hr = chain ?', '    if (!chain) nb_present_begin();\n    HRESULT hr = chain ?')
replace_once('    hle_block_end();', '    if (!chain) { nb_present_end(); if (hr == D3D_OK) nb_pace(); }\n    hle_block_end();')
replace_once('    if (FAILED(hr)) failed("Present", hr);\n    hp2_frames++;\n    if (hp2_frame_hook) hp2_frame_hook();',
             '''    if (hr == D3D_OK) {
        hp2_frames++;
        if (!chain) {
            nb_meter_frame(hp2_frames,nb_draws);
            nb_draws=0;
        }
        if (hp2_frame_hook) hp2_frame_hook();
    } else {
        static uint32_t logged;
        if (logged++ < 4)
            __android_log_print(ANDROID_LOG_WARN, "NativeBridge", "Present returned 0x%08x", (unsigned)hr);
        if (FAILED(hr)) failed("Present", hr);
    }''')
Path(sys.argv[1]).write_text(source)
