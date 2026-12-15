"""Bind Android input context and resolution selection to the retail UI."""
from pathlib import Path


def apply(gen: Path, dest: Path):
    if gen.resolve() == dest.resolve():
        raise ValueError("Input hooks require an isolated overlay")
    for unit, sites in {
        "0013": {"4521E6": 2},  # Controller Options waits here for a raw binding
        "0015": {s: int(s == "45BE90") for s in (
            "45B09C", "45B332", "45BE90", "45C1C8", "45C3CC", "45C6E6",
            "45CA06", "45CD26", "45D07A", "45DB28")},
        "0018": {"46F563": 0, "46E7FC": 1},
    }.items():
        path = dest / f"recomp_{unit}.c"
        code = (path if path.exists() else gen / path.name).read_text()
        for site, kind in sites.items():
            target = "53EB20" if unit == "0018" else "58FC20"
            call = f"    RECOMP_CALL(sub_00{target}); /* 0x00{site}: call 0x{target.lower()} */"
            if code.count(call) != 1:
                raise ValueError(f"Unexpected retail translation at {site}")
            if unit == "0018":
                # Keep the running device, GUI and INI in agreement while the
                # user browses modes. The native list has its own selection.
                wrapped = """#ifdef __ANDROID__
    {
        extern void nb_resolution(uint32_t, uint32_t, int);
        extern uint32_t nb_wide_width, nb_wide_height;
        nb_resolution(MEM32(0x838FA8), MEM32(0x838FAC), %d);
        MEM32(0x838F98) = 0;
        MEM32(0x838FA8) = nb_wide_width;
        MEM32(0x838FAC) = nb_wide_height;
    }
#endif
""" % kind + call
            else:
                wrapped = """#ifdef __ANDROID__
    {
        extern unsigned nb_input_phase(unsigned);
        unsigned previous_phase = nb_input_phase(%d);
#endif
%s
#ifdef __ANDROID__
        nb_input_phase(previous_phase);
    }
#endif""" % (kind, call)
            code = code.replace(call, wrapped)
        if unit == "0013":
            # Reset to Defaults rebuilds an existing player's bindings by a
            # different route from the new-player initialization below.
            for call, body in (
                ("RECOMP_CALL(sub_00536400); /* 0x00451EFB: call 0x536400 */",
                 """        extern void nb_zone_defaults(volatile uint32_t *);
        nb_zone_defaults(&MEM32(MEM32(MEM32(0x836004)+0x44)+0xCB5C));"""),
                ("RECOMP_CALL(sub_0052FF20); /* 0x0044FCAC: call 0x52ff20 */",
                 """        extern void nb_zone_read(unsigned, unsigned, unsigned);
        nb_zone_read(MEM8(ebx+1)&15, MEM8(ebx-1), eax ? MEM32(eax+12) : 0);"""),
            ):
                if code.count(call)!=1:
                    raise ValueError("Unexpected dead zone translation")
                code=code.replace(call, call+"\n#ifdef __ANDROID__\n    {\n"+body+"\n    }\n#endif")
        path.write_text(code)
    driving_controls(gen, dest)


def driving_controls(gen, dest):
    # Retail dispatch resolves the player's bindings first. Merge touch at the
    # resulting action values, including when an action has no pad binding.
    for unit, inserts in {
        "0055": {
            "52C649": """    extern unsigned nb_driving_actions(void);
    unsigned nb_actions = esi ? 0 : nb_driving_actions();
    if (nb_actions & 0x100) ecx=255;
    if (nb_actions & 0x200) MEM32(ebp-12)=255;""",
            "52C6DB": "    if (nb_actions & 1) SET_LO8(eax,255);",
            "52C76F": "    if (nb_actions & 2) SET_LO8(eax,255);",
            "52C9E6": """    if (nb_actions & 0x10) ebx |= 0x10;
    if (nb_actions & 0x20) ebx |= 8;
    if (nb_actions & 4) ebx |= 2;""",
        },
        # The game clears this 32-entry table only when it creates defaults.
        # Each row is axis, rest, end, threshold (quantized to 0..255).
        "0058": {
            "536094": """    {
        extern void nb_zone_defaults(volatile uint32_t *);
        nb_zone_defaults(&MEM32(edi+0xC1A4));
    }""",
        },
    }.items():
        path = dest / f"recomp_{unit}.c"
        code = (path if path.exists() else gen / path.name).read_text()
        for site, body in inserts.items():
            anchor = f"L_00{site}:\n"
            if code.count(anchor) != 1:
                raise ValueError(f"Unexpected action translation at {site}")
            code = code.replace(anchor, anchor+"#ifdef __ANDROID__\n    ;\n"+body+"\n#endif\n")
        path.write_text(code)
