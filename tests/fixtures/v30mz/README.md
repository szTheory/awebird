# V30MZ hand vectors

`vectors.inc` holds original, hand-written CPU cases for behavior the project
checks itself. No expected value was taken from AweBird's core. The files here
contain no third-party code, text or data.

## Format

Each record is an ID, a flags mask, the registers before and after, the memory
before, the changed memory, the port accesses, a stored-flags address (0 for
none), the console model (`true` is SPHINX) and the halted state. The register
order is AX, CX, DX, BX, SP, BP, SI, DI, CS, DS, ES, SS, IP, FLAGS. A set mask
bit is compared and a clear bit is ignored. Both sides of a flags comparison
are given the V30MZ fixed bits, `F002`.

Cases start from CS=1000, IP=0100, DS=2000, ES=3000, SS=4000 and SP=1000, with
the other registers zero and flags `F002` unless a case says otherwise.

## Sources

- **Manual:** NEC V30MZ Preliminary User's Manual, Hardware, document
  A13761EJ1V1UM00, Appendix A Table A-1. It gives encodings, mnemonics and
  clocks. It does not define behavior, and the instruction semantics manual
  (U11301E) was not retrieved.
- **WSCpuTest:** the README of the WonderSwan CPU test at commit `33e0d3b`,
  which reports hardware observations. It has no license, so only facts are
  used, restated here. The test was not run.
- **8086 family:** the usual meaning of the mnemonic on 8086-compatible CPUs.
  No V30MZ-specific source was consulted for that behavior.

| ID | Expected behavior | Source | Confidence |
| --- | --- | --- | --- |
| `hand/shl-count0` | A count of zero sets SF, ZF and PF from the value and keeps CF. AF and OF are masked. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/shr-count0` | As above, for SHR. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/sar-count0` | As above, for SAR. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/daa-9a-af` | AL=`9A` with AF set adds `06` and `60`. OF is masked. | Encoding: manual. The WSCpuTest DAS section says AL > `99` is compared first and describes DAA as the same calculation, so applying that order to DAA is an inference. | MEDIUM |
| `hand/hlt` | The CPU halts with IP past the one-byte instruction. | Encoding and name: manual. Behavior: 8086 family. | MEDIUM |
| `hand/out-dx-al` | Writes AL to the port in DX. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/mov-moffs-al` | Writes AL to the direct address in DS. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/rep-stosb` | Stores AL three times at ES:DI and leaves CX zero. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/inc-ax` | INC of `7FFF` sets OF, SF, AF and PF and keeps CF. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/daa-7a-of` | AL=`7A` adjusts to `80` and sets OF, as the addition would. | Encoding: manual. OF: WSCpuTest. | MEDIUM |
| `hand/mulu-aswan` | MULU clears AF, PF and SF, and clears ZF on ASWAN. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/mulu-sphinx` | MULU clears AF, PF and SF, and sets ZF on SPHINX. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/shl-cl2-of` | For a count above one, OF is CF xor the top bit of the result. AF is masked. | Encoding: manual. OF: WSCpuTest. | MEDIUM |
| `hand/push-sp` | PUSH SP stores the value SP has after the decrement. | Encoding: manual. Stored value: WSCpuTest. | MEDIUM |
| `hand/int3` | `CC` enters vector 3: it pushes the flag image `F603` (stored `0603`), CS and the IP after the instruction, clears IF and TF, then loads IP and CS from 0000:000C. The stacked bytes are listed exactly. | Encoding and clocks: manual Table A-1. Sequence and flag image: manual p.57 and Figure 3-1. | MEDIUM for the pushed order, HIGH for the image |
| `hand/pushf` | PUSHF pushes `F003` as bytes `03 F0` for a stored word `0003`: bits 15-12 and bit 1 come from the image, whatever the stored word holds. | Encoding and clocks: manual Table A-1. Image: manual Figure 3-1. | HIGH for the image |
| `hand/popf` | POPF of `0CD5` stores CF, PF, AF, ZF, SF, DF and OF and leaves SP two higher. The fixed bits are not taken from the word. | Encoding and clocks: manual Table A-1. Writable mask `0FD5`: manual Figure 3-1. | HIGH for the image, MEDIUM for the filter |

## Pending fixes

These cases fail on the current core. `tests/cpu-manifest.h` names each one,
and the CPU test fails when a named case starts passing, so that the entry is
removed with the fix.

| Bug | Difference | Cases | Phase |
| --- | --- | --- | --- |
| B4 | PUSH SP stores SP from before the decrement | every case that runs `54`, or `FF /6` with SP | 23 |
| B5 | Shifts set OF only for a count of one | `hand/shl-cl2-of` | 22 |
| B7 | DAA clears OF | `hand/daa-7a-of` | 22 |
| B8 | MULU sets only CF and OF | `hand/mulu-aswan`, `hand/mulu-sphinx` | 22 |

B6, the value of AF after a shift count of zero, is also mapped to Phase 22.
It has no case yet: its only source is of low confidence and the count-zero
cases mask that flag.
