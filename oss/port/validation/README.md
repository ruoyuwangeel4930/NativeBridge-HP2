# Static ARM64 symbol audit

Run from NativeBridge with an absolute output directory in `out` and the original 32-bit virtual address in `entry_va`.

```bash
python3 -B oss/port/validation/check_symbols.py \
  --catalog "$out/catalog.json" --entries "$out/entries.json" \
  --entry "$entry_va" "$out/combined.o" > "$out/symbols.json"
python3 -B oss/port/validation/selftest.py
```

Use the PE entry **VA** including image base. Both decimal and 0x-prefixed inputs are accepted. The catalog can be a PCRecomp object containing a `functions` array or a bare array. Entries are a JSON array of distinct integer VAs.

A merged AArch64 ELF relocatable from `ld.lld -r` is preferable. Multiple objects and regular archives are also supported. Archives are treated as if every member is selected. Symbol names are resolved across all inputs before undefined symbols are classified. Local code labels are listed separately and cannot satisfy external references.

The alias split uses the catalog’s `entry_kind`. A label can lead to a separate body or a generated stub. The actual stub count is available in the lifting pass’s `alias_stubs` statistic. Definitions in this audit count external text or weak function symbols with exact `sub_XXXXXXXX` names. A complete report establishes symbol coverage only. Empty bodies and incorrect translations can still define symbols.

The script invokes Android NDK `llvm-readelf` and `llvm-nm` and reads the Android libc export table at API 28 by default. Supply `--api`, `--nm` and `--libc` for a different configuration. `unresolved.non_libc` lists strong external names other than subroutine references or libc exports. This can include libm and compiler helpers. Optional weak symbols are separate.

Default exit 0 means a valid report was produced. With `--strict`, exit 2 flags missing required coverage, unresolved strong names outside libc or duplicate strong definitions. Invalid inputs and tool failures exit 1. The self-test creates temporary synthetic objects under `out/isoport-validate` and never runs them.
