# Reciprocal and inverse square root

[nb_recip.h](nb_recip.h) implements numerical approximations for the 3DNow! seed and refinement instructions. Each 64-bit argument contains two lanes. Seed instructions read the low source lane and duplicate the result. Refinement proceeds per lane.

For an input with identical lanes, use

```c
uint64_t r = nb_pfrcp(0, b);
uint64_t reciprocal = nb_pfrcpit2(nb_pfrcpit1(b, r), r);
uint64_t s = nb_pfrsqrt(0, b);
uint64_t squared = nb_recip_square(s);
uint64_t rsqrt = nb_pfrcpit2(nb_pfrsqit1(b, squared), s);
```

Keep the first iteration's compressed significand bits intact until the second iteration. Treating the intermediate as a normal float can corrupt the correction. Integer arithmetic keeps results independent of host rounding and flush modes.

The host tests exercise 520,192 inputs per chain. The maximum deviation in the sampled non-flushed results was one ULP. The approximation has not been compared instruction by instruction against AMD silicon. Run `bash scripts/check.sh` for the host checks or `bash oss/port/recip/check.sh` with the Android NDK for cross-link and ELF checks.

The implementation references the [AMD 3DNow! Technology Manual](https://www.amd.com/content/dam/amd/en/documents/archived-tech-docs/programmer-references/21928.pdf), tables 14–18, and [AMD64 Architecture Programmer's Manual, Volume 5](https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/programmer-references/26569.pdf), pages 115–128.
