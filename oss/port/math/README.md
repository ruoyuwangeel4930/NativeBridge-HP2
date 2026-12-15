# Packed 3DNow! arithmetic

[nb3d.h](nb3d.h) implements two-lane arithmetic as GNU C11 inline functions of the form `uint64_t fn(uint64_t dst, uint64_t src)`. Each lane stores a binary32 value or a signed doubleword. These helpers operate on register bits.

| Functions | Operation |
| --- | --- |
| `pfadd`, `pfmul`, `pfsub`, `pfsubr` | Lane-wise arithmetic with explicit subtraction order |
| `pfacc`, `pfnacc`, `pfpnacc` | Horizontal sums and differences across each operand |
| `pfcmpeq`, `pfcmpge`, `pfcmpgt` | Per-lane masks |
| `pfmin`, `pfmax`, `pi2fd`, `pf2id`, `pswapd` | Selection, conversion and lane swap |

Use `-ffp-contract=off -fno-fast-math` for the host tests. Run `bash scripts/check.sh` from the repository root. The synthetic checks cover selected edge cases. Full instruction equivalence on original AMD hardware remains unverified. See [reciprocal helpers](../recip/README.md) for the approximate operations.
