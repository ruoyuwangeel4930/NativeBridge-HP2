"""Keep HP2's optional vehicle driver actor valid across its guest lifetime."""

from pathlib import Path

DECL = """void nb_driver_forget(uint32_t driver, uint32_t actor);
void nb_driver_reconcile(uint32_t driver, uint32_t site);"""
# Guest VA, expected C operation, insertion before the instruction.
HOOKS = {
    0: [
        ("00401D93", "MEM32(esi) = 0x006584F4u;", "nb_driver_forget(0, esi);"),
    ],
    6: [
        ("0042AF6E", "SET_LO8(eax, MEM8(esi + 0x364));", "nb_driver_reconcile(esi + 0x358u, 0x42af6eu);"),
        ("0042DAE2", "MEM32(eax + 0x34) = ecx;", "nb_driver_forget(eax, 0);"),
        ("0042DAF0", "RECOMP_FLAGS_OUT();", "nb_driver_forget(ecx, 0);"),
        ("0042DB73", "SET_LO8(eax, MEM8(esi + 0xC));", "nb_driver_reconcile(esi, 0x42db73u);"),
        ("0042DB87", "MEM8(esi + 0xC) = (uint8_t)(0);", "nb_driver_forget(esi, 0);"),
    ],
    7: [
        ("0042DCCF", "MEM8(edi + 0xC) = (uint8_t)(1);", "nb_driver_bind(edi, esi);"),
        ("0042DD16", "SET_LO8(eax, MEM8(ecx + 0xC));", "nb_driver_reconcile(ecx, 0x42dd16u);"),
        ("0042DE06", "SET_LO8(eax, MEM8(esi + 0xC));", "nb_driver_reconcile(esi, 0x42de06u);"),
    ],
}


def apply(gen: Path, dest: Path):
    """Apply after static translation and any other guest fixes. Fail on drift."""
    code = Path(__file__).with_name("binding.inc").read_text()
    files = {}
    for unit, hooks in HOOKS.items():
        out = dest / f"recomp_{unit:04d}.c"
        source = out if out.is_file() else gen / out.name
        lines = source.read_text().splitlines(keepends=True)
        for va, op, hook in hooks:
            sites = [i for i, line in enumerate(lines) if f"/* 0x{va}:" in line and op in line]
            if len(sites) != 1:
                raise ValueError(f"VehicleDriver hook {va} matched {len(sites)} times in {source}")
            i = sites[0]
            if lines[i - 1].strip() != hook:
                lines.insert(i, f"    {hook}\n")
        data = "".join(lines)
        start, end = "/* NB_DRIVER_BEGIN */\n", "/* NB_DRIVER_END */\n"
        block = start + (code if unit == 7 else DECL) + "\n" + end
        if start in data:
            a = data.index(start)
            b = data.index(end, a) + len(end)
            data = data[:a] + block + data[b:]
        else:
            a = data.index('#include <string.h>\n') + len('#include <string.h>\n')
            data = data[:a] + block + data[a:]
        files[out] = data
    dest.mkdir(parents=True, exist_ok=True)
    for out, data in files.items():
        out.write_text(data)
