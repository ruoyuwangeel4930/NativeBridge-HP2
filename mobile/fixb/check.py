"""Check the release driver's cleanup path without starting the game.

Run with out/upstream/.venv/bin/python -B mobile/fixb/check.py after extend.py.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

import pefile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from guest import IMAGE_SHA, OUT, PC, digest


def cleanup(resolved, marker, pop_bytes, count):
    # Model guest pushes and pops only. The driver registered slot 1.
    # Balanced helper calls cancel out, including the base lock's deletion.
    slot, driver, caller_edi = 0x851F1C, 0x11000000, 0x12000000
    stack = [1, marker]             # 63CD47/49: flag and virtual call
    stack.extend([slot, marker])    # 639640/43: save ESI, call destructor
    # 639688 tail-jumps to the base destructor, preserving the return slot.
    stack.extend([driver, caller_edi])  # 6385D0/D1: save ESI and EDI
    for _ in range(count):
        stack.append(1)            # 638617: argument to node deletion
        if resolved:
            stack.append(marker)
            del stack[-(pop_bytes // 4):]
    edi, esi = stack.pop(), stack.pop()  # 638631/32
    stack.pop()                         # 63BF79: tail return
    free_driver = bool(stack[-3] & 1)   # 639648: [esp + 8]
    eax, esi = esi, stack.pop()         # 639658/5A
    del stack[-2:]                      # 63965B: ret 4
    return (esi + 4, len(stack) * 4, free_driver, eax, edi)


def check(ext):
    image = OUT / 'data/game/NFSHP2.exe'
    if digest(image) != IMAGE_SHA:
        raise ValueError('Wrong input image')
    with pefile.PE(str(image), fast_load=True) as pe:
        def pointer(addr):
            return struct.unpack('<I', pe.get_data(addr - pe.OPTIONAL_HEADER.ImageBase, 4))[0]

        # These single-slot vtables have too few code-pointer neighbours for
        # the dense-table heuristic. The second is preventive coverage.
        driver_table = pointer(0x63CE6C)
        other_table = pointer(0x43D496)
        target, other = pointer(driver_table), pointer(other_table)
        assert (driver_table, target) == (0x66EA30, 0x63CEF0)
        assert (other_table, other) == (0x658E24, 0x43D600)
        required = {pointer(v) for v in (0x66E794, 0x66E620, 0x66EA44, driver_table, other_table)}
    required.update((0x6385D0, 0x63BF60, 0x63CF10, 0x63A280, 0x639510))
    table = (ext / 'dispatch.c').read_text()
    entries = {int(x, 16) for x in re.findall(r'\{0x([0-9A-F]{8})u,sub_\1\}', table)}
    runtime = (PC / 'recomp32/recomp_types.h').read_text()
    marker = int(re.search(r'#define RECOMP_RETADDR (0x\w+)u', runtime)[1], 16)
    assert cleanup(False, marker, 0, 1) == (0xDEAD0004, 4, False, 0x12000000, 1)
    missing = sorted(required - entries)
    if missing:
        raise ValueError('Unresolved cleanup targets ' + ', '.join(map(hex, missing)))

    chunk = (ext / 'recomp_9000.c').read_text()
    def translated_body(addr):
        return chunk.split(f'void sub_{addr:08X}(void) {{', 1)[1].split('\n}', 1)[0]

    body = translated_body(target)
    assert re.search(r'esp \+= 8; .*0x0043D64E: ret 4', translated_body(other))
    assert 'RECOMP_CALL(sub_0063CF10)' in body and 'RECOMP_CALL(sub_0063A280)' in body
    assert 'UNIMPLEMENTED' not in body
    pop_bytes = int(re.search(r'esp \+= (\d+); .*0x0063CF0B: ret 4', body)[1])
    assert pop_bytes == 8
    for count in (0, 1, 2, 64):
        assert cleanup(True, marker, pop_bytes, count) == (0x851F20, 0, True, 0x11000000, 0x12000000)
    print('PASS 0x63cef0 and 0x43d600 mapped, ret 4 verified. Stack model reproduced 0xdead0004 on miss, '
          'balanced on 0/1/2/64 nodes with next slot 0x851f20.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('extended', nargs='?', type=Path, default=OUT / 'extended')
    check(parser.parse_args().extended)
