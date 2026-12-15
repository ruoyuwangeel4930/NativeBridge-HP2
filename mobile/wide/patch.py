"""Apply the retail widescreen changes to two generated translation units."""
from pathlib import Path


def _replace(text, before, after):
    if text.count(after) == 1:
        return text
    if text.count(before) != 1:
        raise ValueError("Unexpected retail translation at " + before.splitlines()[0])
    return text.replace(before, after, 1)


def apply(gen: Path, dest: Path):
    dest.mkdir(parents=True, exist_ok=True)
    if dest.resolve() == gen.resolve():
        raise ValueError("Widescreen patches require a separate output directory")
    for unit, function in (("0002", "0040D620"), ("0060", "0053F280")):
        path = dest / ("recomp_" + unit + ".c")
        code = (path if path.exists() else gen / path.name).read_text()
        start = code.index("void sub_" + function + "(void) {")
        end = code.index("\nvoid sub_", start + 1)
        body = code[start:end]
        if unit == "0002":
            # The generated call pushes its own return address. Here esp points
            # to the first float argument (angle), followed by the aspect.
            call = "    RECOMP_CALL(sub_0054D6A0); /* 0x0040D680: call 0x54d6a0 */"
            body = _replace(body, call, """    {
        extern void nb_wide_lens(float, float, volatile float *);
        nb_wide_lens((float)MEM32(ecx + 0x14) * MEMF(ecx + 0x11C),
                     (float)MEM32(ecx + 0x18) * MEMF(ecx + 0x120),
                     &MEMF(esp));
    }
""" + call)
        else:
            # Only relax the two FE constants. Keep the mode index, device,
            # dimensions, colour format and depth checks in the guest.
            for label, register, constant, name in (
                ("0053F2E7", "edi", "0x320u", "nb_wide_width"),
                ("0053F2EF", "ebx", "0x258u", "nb_wide_height"),
            ):
                prefix = f"L_{label}:\n    /* cmp {register}, {constant} */ /* 0x{label}: cmp {register}, {constant[:-1]} */\n"
                flags = f"    _flag_a = (uint32_t)({register}); _flag_b = (uint32_t)({constant});"
                body = _replace(body, prefix + flags,
                                prefix + "    { extern uint32_t " + name + ";\n    " +
                                flags.replace(constant, name) + " }")
        updated = code[:start] + body + code[end:]
        if updated != code or not path.exists():
            tmp = path.with_suffix(".pending")
            tmp.write_text(updated)
            tmp.replace(path)
